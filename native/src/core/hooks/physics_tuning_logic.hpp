#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>

#include <swofty_api.h>

// Physics tuning (SwoftyPhysicsOps): the physics material records by code, the loose barrier props' activation impulse,
// rope and chain joints, and the car collision effects' scrape speed and impact cooldown. Offsets are the KB build's,
// from research/r1-contact-re.md and re/research/barriers_tecpro_tyres.md; the core turns each part on only when its
// rows have an independent agree.

namespace swofty_core::hooks::physics_tuning {

// A material record (the library entry, also what a contact's +0x48/+0x50 and a geom's +0xe0 point at): +0 the code,
// then ten floats from +4. The pair builder (Ne_PhysMaterial_CombinePair) rewrites +0x18..+0x28 only when a side has
// +0x18 or +0x1c above zero; otherwise its cache keeps the previous pair's values.
constexpr uintptr_t MATERIAL_CODE = 0x0, MATERIAL_FIELDS = 0x4;
constexpr uint32_t MATERIAL_FIELD_COUNT = SWOFTY_MATERIAL_FIELD_COUNT, SOFT_FIRST = SWOFTY_MATERIAL_SOFT_K_MIN,
                   MAX_MATERIALS = 128;

constexpr uintptr_t field_offset(uint32_t field) { return MATERIAL_FIELDS + 4 * uintptr_t(field); }

struct Range {
    float lo, hi;
};

constexpr Range MATERIAL_RANGES[MATERIAL_FIELD_COUNT] = {
    {0, 1}, {0, 10}, {0, 1}, {0, 100}, {0, 100}, {0, 1e7f}, {0, 1e7f}, {0, 1e7f}, {0, 1e7f}, {0, 500},
};

struct Material {
    uint32_t code = 0;
    float f[MATERIAL_FIELD_COUNT] = {};
};

inline bool soft(const Material &m)
{
    for (uint32_t i = SOFT_FIRST; i < MATERIAL_FIELD_COUNT; i++)
        if (m.f[i] > 0)
            return true;
    return false;
}

inline bool gates_softness(const float *f) { return f[SOFT_FIRST] > 0 || f[SOFT_FIRST + 1] > 0; }

// A write that leaves softness on a record whose minimum K and S are both zero never reaches a pair, so it is refused.
inline int check_write(const Material &now, uint32_t field, float value, Material &next)
{
    if (field >= MATERIAL_FIELD_COUNT || !std::isfinite(value) || value < MATERIAL_RANGES[field].lo ||
        value > MATERIAL_RANGES[field].hi)
        return SWOFTY_ASSET_INVALID;
    next = now;
    next.f[field] = value;
    if (soft(next) && !gates_softness(next.f))
        return SWOFTY_ASSET_INVALID;
    return SWOFTY_ASSET_OK;
}

// The library Ne_Phys_ParseMaterials fills: count records of stride bytes from records.
struct Library {
    uintptr_t records = 0;
    uint32_t count = 0, stride = 0;
};

template <class Read> uintptr_t find(const Library &lib, uint32_t code, Read &&read)
{
    if (!lib.records || !lib.stride)
        return 0;
    for (uint32_t i = 0; i < lib.count && i < MAX_MATERIALS; i++) {
        uintptr_t rec = lib.records + uintptr_t(i) * lib.stride;
        uint32_t c = 0;
        if (read(rec + MATERIAL_CODE, &c, sizeof c) && c == code)
            return rec;
    }
    return 0;
}

// The stock values of every record the core writes, kept so reset() puts them back.
class Stock {
public:
    const Material *get(uint32_t code) const
    {
        for (uint32_t i = 0; i < n_; i++)
            if (m_[i].code == code)
                return &m_[i];
        return nullptr;
    }
    bool keep(const Material &m)
    {
        if (get(m.code))
            return true;
        if (n_ == MAX_MATERIALS)
            return false;
        m_[n_++] = m;
        return true;
    }
    void clear() { n_ = 0; }

private:
    Material m_[MAX_MATERIALS];
    uint32_t n_ = 0;
};

// Ne_PhysMaterial_CombinePair's stale softness: when neither side gates softness the game leaves +0x18..+0x28 of its
// pair cache as the previous pair left them. The fix writes their geometric mean, which is what the game writes when
// a side does gate it. Nothing to do when the result is one of the two records (a == b) or a side gates it.
inline bool fix_pair_softness(const float *a, const float *b, float *pair)
{
    if (pair == a || pair == b || gates_softness(a) || gates_softness(b))
        return false;
    for (uint32_t i = SOFT_FIRST; i < MATERIAL_FIELD_COUNT; i++) {
        float p = a[i] * b[i];
        pair[i] = p > 0 ? std::sqrt(p) : 0;
    }
    return true;
}

// Loose barrier props. The rope a loose piece hangs on (descriptor +0x188, distance mode +0x1a0 = 1) is 0.3 m for
// TecPro and 1.0 m for tyre walls, the only two values the game writes there, so the stock length tells the kind.
// Chain joints (TecPro neighbours, +0x1a0 = 0): linear limits at +0x20 (lower) and +0x30 (upper), rotation limit
// +0x144 and its K +0x14c, twist limit +0x160 and its K +0x168.
constexpr uintptr_t JOINT_REST = 0x188, JOINT_MODE = 0x1a0, JOINT_LIMIT_LO = 0x20, JOINT_LIMIT_HI = 0x30, JOINT_ROTATION = 0x144,
                    JOINT_ROTATION_K = 0x14c, JOINT_TWIST = 0x160, JOINT_TWIST_K = 0x168;
constexpr uintptr_t BREAKABLE_NAME = 0x28, BREAKABLE_ACTIVATION = 0xe8;
constexpr float STOCK_ROPE[SWOFTY_PROP_COUNT] = {0.3f, 1.0f};
constexpr float STOCK_ACTIVATION = 200.0f;

constexpr Range BREAKABLE_RANGES[SWOFTY_BREAKABLE_FIELD_COUNT] = {
    {1, 1e6f}, {0.05f, 10}, {0.1f, 10}, {0.1f, 10}, {0.1f, 10},
};

inline int prop_of_rope(float stock)
{
    for (int p = 0; p < int(SWOFTY_PROP_COUNT); p++)
        if (std::fabs(stock - STOCK_ROPE[p]) < 1e-4f)
            return p;
    return -1;
}

inline int prop_of_name(const char *name)
{
    if (!name)
        return -1;
    if (std::strstr(name, "tecpro"))
        return SWOFTY_PROP_TECPRO;
    if (std::strstr(name, "physical_tyres"))
        return SWOFTY_PROP_TYRE_WALL;
    return -1;
}

// What an addon set per prop kind; 0 means stock (every valid value is above 0).
class Breakables {
public:
    int set(uint32_t prop, uint32_t field, float value)
    {
        if (prop >= SWOFTY_PROP_COUNT || field >= SWOFTY_BREAKABLE_FIELD_COUNT ||
            (field >= SWOFTY_BREAKABLE_CHAIN_LINEAR_SCALE && prop != SWOFTY_PROP_TECPRO))
            return SWOFTY_ASSET_INVALID;
        if (value != 0 && (!std::isfinite(value) || value < BREAKABLE_RANGES[field].lo || value > BREAKABLE_RANGES[field].hi))
            return SWOFTY_ASSET_INVALID;
        v_[prop][field].store(value, std::memory_order_relaxed);
        return SWOFTY_ASSET_OK;
    }
    float get(uint32_t prop, uint32_t field) const
    {
        float v = v_[prop][field].load(std::memory_order_relaxed);
        if (v != 0)
            return v;
        if (field == SWOFTY_BREAKABLE_ACTIVATION_IMPULSE)
            return STOCK_ACTIVATION;
        return field == SWOFTY_BREAKABLE_ROPE_LENGTH ? STOCK_ROPE[prop] : 1.0f;
    }
    bool changed(uint32_t prop, uint32_t field) const { return v_[prop][field].load(std::memory_order_relaxed) != 0; }

private:
    std::atomic<float> v_[SWOFTY_PROP_COUNT][SWOFTY_BREAKABLE_FIELD_COUNT] = {};
};

// The rope sites: the descriptor's stock rest length picks the prop kind and the set length replaces it.
inline bool apply_rope(const Breakables &b, uintptr_t desc)
{
    auto *rest = reinterpret_cast<float *>(desc + JOINT_REST);
    int prop = prop_of_rope(*rest);
    if (prop < 0 || !b.changed(uint32_t(prop), SWOFTY_BREAKABLE_ROPE_LENGTH))
        return false;
    *rest = b.get(uint32_t(prop), SWOFTY_BREAKABLE_ROPE_LENGTH);
    return true;
}

// The chain site: scales the linear limits, the rotation and twist limits and their stiffness.
inline bool apply_chain(const Breakables &b, uintptr_t desc)
{
    constexpr uint32_t P = SWOFTY_PROP_TECPRO;
    bool any = false;
    if (b.changed(P, SWOFTY_BREAKABLE_CHAIN_LINEAR_SCALE)) {
        float k = b.get(P, SWOFTY_BREAKABLE_CHAIN_LINEAR_SCALE);
        for (uintptr_t at : {JOINT_LIMIT_LO, JOINT_LIMIT_HI})
            for (uintptr_t i = 0; i < 3; i++)
                reinterpret_cast<float *>(desc + at)[i] *= k;
        any = true;
    }
    if (b.changed(P, SWOFTY_BREAKABLE_CHAIN_ANGULAR_SCALE)) {
        float k = b.get(P, SWOFTY_BREAKABLE_CHAIN_ANGULAR_SCALE);
        *reinterpret_cast<float *>(desc + JOINT_ROTATION) *= k;
        *reinterpret_cast<float *>(desc + JOINT_TWIST) *= k;
        any = true;
    }
    if (b.changed(P, SWOFTY_BREAKABLE_CHAIN_STIFFNESS_SCALE)) {
        float k = b.get(P, SWOFTY_BREAKABLE_CHAIN_STIFFNESS_SCALE);
        *reinterpret_cast<float *>(desc + JOINT_ROTATION_K) *= k;
        *reinterpret_cast<float *>(desc + JOINT_TWIST_K) *= k;
        any = true;
    }
    return any;
}

// After Game_Breakable_ParseActivation: a TecPro or tyre wall prop (by the name at +0x28) gets the set impulse.
template <class ReadName> bool apply_activation(const Breakables &b, uintptr_t comp, ReadName &&name_of)
{
    int prop = prop_of_name(name_of(comp + BREAKABLE_NAME));
    if (prop < 0 || !b.changed(uint32_t(prop), SWOFTY_BREAKABLE_ACTIVATION_IMPULSE))
        return false;
    *reinterpret_cast<float *>(comp + BREAKABLE_ACTIVATION) = b.get(uint32_t(prop), SWOFTY_BREAKABLE_ACTIVATION_IMPULSE);
    return true;
}

// The car collision effects manager (the ctx Car_CollisionVfx_OnContact is registered with in each car's 15 collision
// listener slots {fn, ctx} at CarLive +0x9db8): +0x5a0 the slide speed a scrape needs, +0x5a4 the impact cooldown (s).
constexpr uintptr_t CAR_LISTENERS = 0x9db8, LISTENER_STRIDE = 0x10;
constexpr uint32_t LISTENER_SLOTS = 15;
constexpr uintptr_t VFX_FIELDS[SWOFTY_COLLISION_VFX_FIELD_COUNT] = {0x5a0, 0x5a4};
constexpr Range VFX_RANGES[SWOFTY_COLLISION_VFX_FIELD_COUNT] = {{0, 100}, {0, 10}};

template <class Read> uintptr_t vfx_manager(uintptr_t car, uintptr_t on_contact, Read &&read)
{
    if (!car || !on_contact)
        return 0;
    for (uint32_t i = 0; i < LISTENER_SLOTS; i++) {
        uintptr_t slot = car + CAR_LISTENERS + uintptr_t(i) * LISTENER_STRIDE, fn = 0, ctx = 0;
        if (read(slot, &fn, sizeof fn) && fn == on_contact && read(slot + 8, &ctx, sizeof ctx))
            return ctx;
    }
    return 0;
}

inline bool vfx_valid(uint32_t field, float value)
{
    return field < SWOFTY_COLLISION_VFX_FIELD_COUNT && std::isfinite(value) && value >= VFX_RANGES[field].lo &&
           value <= VFX_RANGES[field].hi;
}

}
