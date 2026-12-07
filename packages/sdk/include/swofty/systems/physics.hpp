// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
#include <cstdint>
#include <optional>
#include <swofty/systems/contacts.hpp>
#include <swofty_api.h>

#if defined(_WIN32)
#include <windows.h>
#endif

// Physics tuning: the game's physics material records by code, the loose barrier props (activation impulse, the rope
// each loose piece hangs on, the TecPro chain joints) and the car collision effects' thresholds (swofty_api.h,
// SwoftyPhysicsOps). Every call is safe from any thread. Experimental.

namespace swofty::physics {

using contacts::material;
using Result = contacts::Result;

enum class MaterialField : uint32_t {
    restitution = SWOFTY_MATERIAL_RESTITUTION,
    friction = SWOFTY_MATERIAL_FRICTION,
    cfm = SWOFTY_MATERIAL_CFM,
    correction_velocity = SWOFTY_MATERIAL_CORRECTION_VELOCITY,
    min_bounce_velocity = SWOFTY_MATERIAL_MIN_BOUNCE_VELOCITY,
    soft_k_min = SWOFTY_MATERIAL_SOFT_K_MIN,
    soft_s_min = SWOFTY_MATERIAL_SOFT_S_MIN,
    soft_k_max = SWOFTY_MATERIAL_SOFT_K_MAX,
    soft_s_max = SWOFTY_MATERIAL_SOFT_S_MAX,
    speed_for_max_softness = SWOFTY_MATERIAL_SPEED_FOR_MAX_SOFTNESS,
    damage_scale = SWOFTY_MATERIAL_DAMAGE_SCALE,
};

enum class Prop : uint32_t { tecpro = SWOFTY_PROP_TECPRO, tyre_wall = SWOFTY_PROP_TYRE_WALL };

enum class BreakableField : uint32_t {
    activation_impulse = SWOFTY_BREAKABLE_ACTIVATION_IMPULSE,
    rope_length = SWOFTY_BREAKABLE_ROPE_LENGTH,
    chain_linear_scale = SWOFTY_BREAKABLE_CHAIN_LINEAR_SCALE,
    chain_angular_scale = SWOFTY_BREAKABLE_CHAIN_ANGULAR_SCALE,
    chain_stiffness_scale = SWOFTY_BREAKABLE_CHAIN_STIFFNESS_SCALE,
};

enum class Part : uint32_t {
    materials = SWOFTY_PHYSICS_PART_MATERIALS,
    damage_scale = SWOFTY_PHYSICS_PART_DAMAGE_SCALE,
    ropes = SWOFTY_PHYSICS_PART_ROPES,
    chains = SWOFTY_PHYSICS_PART_CHAINS,
    activation = SWOFTY_PHYSICS_PART_ACTIVATION,
    collision_vfx = SWOFTY_PHYSICS_PART_COLLISION_VFX,
    pairs = SWOFTY_PHYSICS_PART_PAIRS,
};

enum class CollisionVfx : uint32_t {
    scrape_speed = SWOFTY_COLLISION_VFX_SCRAPE_SPEED,
    scrape_cooldown = SWOFTY_COLLISION_VFX_SCRAPE_COOLDOWN,
};

namespace detail {

inline std::atomic<const SwoftyPhysicsOps *> &override_table()
{
    static std::atomic<const SwoftyPhysicsOps *> t{nullptr};
    return t;
}

inline const SwoftyPhysicsOps *table()
{
    if (auto t = override_table().load())
        return t;
#if defined(_WIN32)
    static std::atomic<const SwoftyPhysicsOps *> found{nullptr};
    if (auto t = found.load())
        return t;
    HMODULE core = GetModuleHandleW(L"swofty_core.dll");
    auto get = core ? reinterpret_cast<SwoftyCorePhysicsOpsFn>(GetProcAddress(core, "SwoftyCorePhysicsOps")) : nullptr;
    const SwoftyPhysicsOps *t = get ? get() : nullptr;
    found = t;
    return t;
#else
    return nullptr;
#endif
}

inline const SwoftyPhysicsOps *live()
{
    auto t = table();
    return t && t->version >= 1 && t->available && t->available() ? t : nullptr;
}

template <class F> std::optional<float> read(F &&get)
{
    float v = 0;
    return get(&v) == SWOFTY_ASSET_OK ? std::optional<float>(v) : std::nullopt;
}

}

inline void set_table(const SwoftyPhysicsOps *t) { detail::override_table() = t; }

inline bool available() { return detail::live() != nullptr; }

// Result::ok when the part works now, Result::late when it is on but has nothing to work on yet this session (no car
// on track, the materials not parsed, no effects manager built), Result::unavailable when it is off in this core.
inline Result state(Part p)
{
    auto t = detail::table();
    return t && t->version >= 2 && t->state ? contacts::detail::result(t->state(uint32_t(p))) : Result::unavailable;
}

// The getters with the reason when there is no value: late, unavailable or invalid.
inline Result get(uint32_t code, MaterialField f, float &out)
{
    auto t = detail::live();
    return t ? contacts::detail::result(t->material_get(code, uint32_t(f), &out)) : Result::unavailable;
}

inline Result get(Prop p, BreakableField f, float &out)
{
    auto t = detail::live();
    return t ? contacts::detail::result(t->breakable_get(uint32_t(p), uint32_t(f), &out)) : Result::unavailable;
}

inline Result get(CollisionVfx f, float &out)
{
    auto t = detail::live();
    return t ? contacts::detail::result(t->collision_vfx_get(uint32_t(f), &out)) : Result::unavailable;
}

// A material record's field; empty with no car on track, for an unknown code, or when unavailable.
inline std::optional<float> get(uint32_t code, MaterialField f)
{
    auto t = detail::live();
    return t ? detail::read([&](float *v) { return t->material_get(code, uint32_t(f), v); }) : std::nullopt;
}

// Softness reaches a pair only when both materials have it, and a record with softness needs soft_k_min or soft_s_min
// above zero: write that first.
inline Result set(uint32_t code, MaterialField f, float value)
{
    auto t = detail::live();
    return t ? contacts::detail::result(t->material_set(code, uint32_t(f), value)) : Result::unavailable;
}

inline Result reset(uint32_t code)
{
    auto t = detail::live();
    return t ? contacts::detail::result(t->material_reset(code)) : Result::unavailable;
}

// The fields one pair override replaces; any field left out stays the game's geometric mean. damage_scale is not a
// pair field (set_pair answers Result::invalid for it).
class MaterialPair {
public:
    MaterialPair &set(MaterialField f, float value)
    {
        uint32_t i = uint32_t(f);
        if (i < SWOFTY_MATERIAL_PAIR_FIELD_COUNT) {
            raw_.mask |= 1u << i;
            raw_.values[i] = value;
        } else
            raw_.mask |= 1u << 31;
        return *this;
    }
    const SwoftyMaterialPair &raw() const { return raw_; }

private:
    SwoftyMaterialPair raw_{sizeof(SwoftyMaterialPair), 0, {}};
};

// An override for the contact between two different materials, in either order (version 3 cores).
inline Result set_pair(uint32_t code_a, uint32_t code_b, const MaterialPair &pair)
{
    auto t = detail::live();
    return t && t->version >= 3 && t->pair_set ? contacts::detail::result(t->pair_set(code_a, code_b, &pair.raw()))
                                               : Result::unavailable;
}

inline Result reset_pair(uint32_t code_a, uint32_t code_b)
{
    auto t = detail::live();
    return t && t->version >= 3 && t->pair_reset ? contacts::detail::result(t->pair_reset(code_a, code_b))
                                                 : Result::unavailable;
}

inline Result reset_all_pairs()
{
    auto t = detail::live();
    return t && t->version >= 3 && t->pair_reset_all ? contacts::detail::result(t->pair_reset_all()) : Result::unavailable;
}

inline std::optional<float> get(Prop p, BreakableField f)
{
    auto t = detail::live();
    return t ? detail::read([&](float *v) { return t->breakable_get(uint32_t(p), uint32_t(f), v); }) : std::nullopt;
}

// 0 puts the stock value back. The chain scales are TecPro only.
inline Result set(Prop p, BreakableField f, float value)
{
    auto t = detail::live();
    return t ? contacts::detail::result(t->breakable_set(uint32_t(p), uint32_t(f), value)) : Result::unavailable;
}

inline std::optional<float> get(CollisionVfx f)
{
    auto t = detail::live();
    return t ? detail::read([&](float *v) { return t->collision_vfx_get(uint32_t(f), v); }) : std::nullopt;
}

// Written to the game's collision effects manager now; set it again after car.built.
inline Result set(CollisionVfx f, float value)
{
    auto t = detail::live();
    return t ? contacts::detail::result(t->collision_vfx_set(uint32_t(f), value)) : Result::unavailable;
}

}
