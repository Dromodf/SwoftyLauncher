// Host-native unit test for the core's physics tuning (native/src/core/hooks/physics_tuning_logic.hpp) and the SDK's
// physics header. Built and run by native/test/run_tests.sh physics_tuning.

#include "core/hooks/physics_tuning_logic.hpp"

#include <swofty/systems/physics.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace pt = swofty_core::hooks::physics_tuning;
namespace ph = swofty::physics;

static int failed = 0;

static void expect(bool ok, const char *what)
{
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        failed++;
}

static bool near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

static_assert(offsetof(SwoftyPhysicsOps, available) == 8 && offsetof(SwoftyPhysicsOps, material_get) == 16 &&
              offsetof(SwoftyPhysicsOps, material_reset) == 32 && offsetof(SwoftyPhysicsOps, breakable_set) == 48 &&
              offsetof(SwoftyPhysicsOps, collision_vfx_set) == 64 && sizeof(SwoftyPhysicsOps) == 72);
static_assert(pt::field_offset(SWOFTY_MATERIAL_RESTITUTION) == 0x4 && pt::field_offset(SWOFTY_MATERIAL_SOFT_K_MIN) == 0x18 &&
              pt::field_offset(SWOFTY_MATERIAL_SOFT_S_MIN) == 0x1c &&
              pt::field_offset(SWOFTY_MATERIAL_SPEED_FOR_MAX_SOFTNESS) == 0x28);

static auto reader()
{
    return [](uintptr_t at, void *out, size_t n) {
        std::memcpy(out, reinterpret_cast<const void *>(at), n);
        return true;
    };
}

static pt::Material stock(uint32_t code, float friction)
{
    pt::Material m;
    m.code = code;
    m.f[SWOFTY_MATERIAL_FRICTION] = friction;
    m.f[SWOFTY_MATERIAL_CFM] = 0.01f;
    m.f[SWOFTY_MATERIAL_CORRECTION_VELOCITY] = 1;
    return m;
}

static void test_writes()
{
    pt::Material now = stock(ph::material("BARR"), 0.4f), next;
    expect(pt::check_write(now, SWOFTY_MATERIAL_RESTITUTION, 0.3f, next) == SWOFTY_ASSET_OK &&
               near(next.f[SWOFTY_MATERIAL_RESTITUTION], 0.3f) && near(next.f[SWOFTY_MATERIAL_FRICTION], 0.4f),
           "a write in range changes only its field");
    expect(pt::check_write(now, SWOFTY_MATERIAL_RESTITUTION, 1.5f, next) == SWOFTY_ASSET_INVALID,
           "restitution above 1 is refused");
    expect(pt::check_write(now, SWOFTY_MATERIAL_FRICTION, NAN, next) == SWOFTY_ASSET_INVALID, "a NaN is refused");
    expect(pt::check_write(now, SWOFTY_MATERIAL_FIELD_COUNT, 1, next) == SWOFTY_ASSET_INVALID, "an unknown field is refused");
    expect(pt::check_write(now, SWOFTY_MATERIAL_SOFT_K_MAX, 5e4f, next) == SWOFTY_ASSET_INVALID,
           "softness on a record with no minimum K or S is refused");
    expect(pt::check_write(now, SWOFTY_MATERIAL_SOFT_K_MIN, 1e4f, next) == SWOFTY_ASSET_OK && pt::soft(next),
           "a minimum K opens softness");
    pt::Material gated = next;
    expect(pt::check_write(gated, SWOFTY_MATERIAL_SOFT_K_MAX, 5e4f, next) == SWOFTY_ASSET_OK,
           "a maximum K on a gated record is taken");
    gated = next;
    expect(pt::check_write(gated, SWOFTY_MATERIAL_SOFT_K_MIN, 0, next) == SWOFTY_ASSET_INVALID,
           "taking the minimum away while softness is left is refused");
    expect(pt::check_write(gated, SWOFTY_MATERIAL_SOFT_K_MAX, 0, next) == SWOFTY_ASSET_OK, "softness can be taken away first");
    expect(pt::check_write(now, SWOFTY_MATERIAL_DAMAGE_SCALE, 0.2f, next) == SWOFTY_ASSET_OK &&
               pt::check_write(now, SWOFTY_MATERIAL_DAMAGE_SCALE, 500, next) == SWOFTY_ASSET_INVALID,
           "the damage scale is range checked");
}

static void test_library()
{
    struct alignas(4) Record {
        uint32_t code;
        float f[10];
        uint8_t pad[0x10];
    } recs[3] = {};
    recs[0].code = ph::material("ASPH");
    recs[1].code = ph::material("BARR");
    recs[1].f[SWOFTY_MATERIAL_FRICTION] = 0.4f;
    recs[2].code = ph::material("TYRW");
    pt::Library lib{reinterpret_cast<uintptr_t>(recs), 3, sizeof(Record)};
    uintptr_t barr = pt::find(lib, ph::material("BARR"), reader());
    expect(barr == reinterpret_cast<uintptr_t>(&recs[1]), "a record is found by code at the library's stride");
    expect(*reinterpret_cast<float *>(barr + pt::field_offset(SWOFTY_MATERIAL_FRICTION)) == 0.4f, "a field reads at its offset");
    expect(!pt::find(lib, ph::material("NONE"), reader()), "an unknown code is not found");
    expect(!pt::find(pt::Library{}, ph::material("BARR"), reader()), "no library finds nothing");

    pt::Stock s;
    expect(s.keep(stock(1, 0.4f)) && s.keep(stock(1, 0.9f)) && near(s.get(1)->f[SWOFTY_MATERIAL_FRICTION], 0.4f),
           "the stock copy is the first one kept");
    bool all = true;
    for (uint32_t i = 2; i <= pt::MAX_MATERIALS; i++)
        all = all && s.keep(stock(i, 0));
    expect(all && !s.keep(stock(9999, 0)) && !s.get(9999), "the stock copies stop at the cap");
}

// The library as a car reaches it: [CarLive +0xd8] module, +0x120 library, +0x128 MECHANICS index; library +0x10
// extension entries, +0x18 parsed latch, +0x28 world; [[world +8] +0x28] the record array.
struct FakeLibrary {
    alignas(16) uint8_t module[0x140] = {}, lib[0x40] = {}, world[0x20] = {}, inner[0x40] = {}, arr[0x28] = {};
    alignas(16) uint8_t entries[2 * 0x18] = {}, recs[3 * 0x180] = {};
    alignas(16) uint8_t ctx[2][0x40] = {};
    uintptr_t contexts[2] = {};

    template <class T> static void put(uint8_t *at, T v) { std::memcpy(at, &v, sizeof v); }
    static uintptr_t a(const void *p) { return reinterpret_cast<uintptr_t>(p); }

    FakeLibrary()
    {
        put(module + pt::MODULE_LIBRARY, a(lib));
        put(module + pt::MODULE_MECHANICS, uint32_t(0));
        put(lib + pt::LIB_EXTENSIONS, a(entries));
        put(lib + pt::LIB_PARSED, uint8_t(1));
        put(lib + pt::LIB_WORLD, a(world));
        put(world + pt::WORLD_STORE, a(inner));
        put(inner + pt::STORE_ARRAY, a(arr));
        put(arr + pt::ARRAY_BASE, a(recs));
        put(arr + pt::ARRAY_COUNT, uint32_t(3));
        put(arr + pt::ARRAY_STRIDE, uintptr_t(0x180));
        put(entries, uintptr_t(0x50));
        put(entries + 0x18, uintptr_t(0xd0));
        const uint32_t codes[3] = {ph::material("DRUB"), ph::material("SCON"), ph::material("TYRW")};
        for (int i = 0; i < 3; i++) {
            put(recs + i * 0x180, codes[i]);
            put(recs + i * 0x180 + pt::field_offset(SWOFTY_MATERIAL_FRICTION), 0.4f);
            put(recs + i * 0x180 + 0x50 + pt::MECHANICS_DAMAGE, 1.0f);
        }
        contexts[0] = a(ctx[0]), contexts[1] = a(ctx[1]);
        put(inner + pt::INNER_COUNT, uint32_t(2));
        put(inner + pt::INNER_CONTEXTS, a(contexts));
        for (auto &c : ctx) {
            put(c + pt::CONTEXT_PAIR_A, a(recs));
            put(c + pt::CONTEXT_PAIR_B, a(recs + 0x180));
        }
    }
};

static void test_library_chain()
{
    static FakeLibrary f;
    pt::Library lib;
    expect(pt::library_of(f.a(f.module), reader(), lib) && lib.records == f.a(f.recs) && lib.count == 3 && lib.stride == 0x180,
           "library: the record array from the module");
    expect(lib.damage == 0x50 + 0x5c, "library: the damage scale sits in the MECHANICS block the extension entry names");
    uintptr_t scon = pt::find(lib, ph::material("SCON"), reader());
    pt::Material m;
    expect(scon == f.a(f.recs + 0x180) && pt::read_material(lib, scon, reader(), m) &&
               near(m.f[SWOFTY_MATERIAL_FRICTION], 0.4f) && near(m.f[SWOFTY_MATERIAL_DAMAGE_SCALE], 1.0f),
           "library: a record's core fields and damage scale read");
    expect(pt::material_field_at(lib, scon, SWOFTY_MATERIAL_DAMAGE_SCALE) == scon + 0xac &&
               pt::material_field_at(lib, scon, SWOFTY_MATERIAL_SPEED_FOR_MAX_SOFTNESS) == scon + 0x28,
           "library: field addresses (damage at +0xac on the stock layout)");
    FakeLibrary::put(f.module + pt::MODULE_MECHANICS, uint32_t(1));
    expect(pt::library_of(f.a(f.module), reader(), lib) && lib.damage == 0xd0 + 0x5c, "library: the index picks the entry");
    FakeLibrary::put(f.entries + 0x18, uintptr_t(0x170));
    expect(pt::library_of(f.a(f.module), reader(), lib) && !lib.damage &&
               !pt::material_field_at(lib, scon, SWOFTY_MATERIAL_DAMAGE_SCALE),
           "library: a block that would run past the record gives no damage scale");
    FakeLibrary::put(f.module + pt::MODULE_MECHANICS, uint32_t(0));
    FakeLibrary::put(f.lib + pt::LIB_PARSED, uint8_t(0));
    expect(!pt::library_of(f.a(f.module), reader(), lib), "library: nothing before the materials are parsed");
    FakeLibrary::put(f.lib + pt::LIB_PARSED, uint8_t(1));
    FakeLibrary::put(f.arr + pt::ARRAY_COUNT, uint32_t(5000));
    expect(!pt::library_of(f.a(f.module), reader(), lib), "library: a count past the cap is refused");
    FakeLibrary::put(f.arr + pt::ARRAY_COUNT, uint32_t(3));

    expect(pt::inner_world(f.a(f.module), reader()) == f.a(f.inner), "pairs: the inner world from the module");
    auto zero = [](uintptr_t at) {
        *reinterpret_cast<uintptr_t *>(at) = 0;
        return true;
    };
    uintptr_t a0 = 0, b1 = 0, keep = 0;
    FakeLibrary::put(f.ctx[0] + 0x30, uintptr_t(0x4458494d));
    expect(pt::forget_pairs(f.a(f.inner), reader(), zero) == 2, "pairs: every worker context is cleared");
    std::memcpy(&a0, f.ctx[0] + pt::CONTEXT_PAIR_A, 8), std::memcpy(&b1, f.ctx[1] + pt::CONTEXT_PAIR_B, 8);
    std::memcpy(&keep, f.ctx[0] + 0x30, 8);
    expect(!a0 && !b1 && keep == 0x4458494d, "pairs: both cached pointers go, the combined record stays");
    FakeLibrary::put(f.inner + pt::INNER_COUNT, uint32_t(500));
    expect(!pt::forget_pairs(f.a(f.inner), reader(), zero) && !pt::forget_pairs(0, reader(), zero),
           "pairs: a count past the cap or no world clears nothing");
}

static void test_pair()
{
    float a[12] = {}, b[12] = {}, pair[12];
    a[SWOFTY_MATERIAL_SOFT_K_MAX] = 4;
    b[SWOFTY_MATERIAL_SOFT_K_MAX] = 9;
    for (float &p : pair)
        p = 7;
    expect(pt::fix_pair_softness(a, b, pair) && near(pair[SWOFTY_MATERIAL_SOFT_K_MAX], 6) &&
               pair[SWOFTY_MATERIAL_SOFT_K_MIN] == 0 && pair[SWOFTY_MATERIAL_SPEED_FOR_MAX_SOFTNESS] == 0,
           "an ungated pair's softness becomes the geometric mean, not the last pair's");
    expect(pair[SWOFTY_MATERIAL_FRICTION] == 7 && pair[10] == 7 && pair[11] == 7,
           "the fix leaves the fields the game computes and nothing past +0x28");
    expect(!pt::fix_pair_softness(a, b, a), "a pair that is one of its records is left alone");
    b[SWOFTY_MATERIAL_SOFT_S_MIN] = 1;
    pair[SWOFTY_MATERIAL_SOFT_K_MAX] = 7;
    expect(!pt::fix_pair_softness(a, b, pair) && pair[SWOFTY_MATERIAL_SOFT_K_MAX] == 7,
           "a pair the game recomputes is left alone");
}

static void test_breakables()
{
    expect(pt::prop_of_rope(0.3f) == SWOFTY_PROP_TECPRO && pt::prop_of_rope(1.0f) == SWOFTY_PROP_TYRE_WALL &&
               pt::prop_of_rope(0.5f) == -1,
           "the stock rope length tells the prop kind");
    expect(pt::prop_of_name("objects/tecpro_barrier_a") == SWOFTY_PROP_TECPRO &&
               pt::prop_of_name("physical_tyres_stack") == SWOFTY_PROP_TYRE_WALL && pt::prop_of_name("cone") == -1 &&
               pt::prop_of_name(nullptr) == -1,
           "the object name tells the prop kind");

    pt::Breakables b;
    expect(near(b.get(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_ACTIVATION_IMPULSE), 200) &&
               near(b.get(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_ROPE_LENGTH), 0.3f) &&
               near(b.get(SWOFTY_PROP_TYRE_WALL, SWOFTY_BREAKABLE_ROPE_LENGTH), 1.0f) &&
               near(b.get(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_CHAIN_LINEAR_SCALE), 1),
           "unset values read as stock");
    expect(b.set(SWOFTY_PROP_TYRE_WALL, SWOFTY_BREAKABLE_CHAIN_LINEAR_SCALE, 2) == SWOFTY_ASSET_INVALID,
           "chain scales are TecPro only");
    expect(b.set(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_ROPE_LENGTH, 50) == SWOFTY_ASSET_INVALID &&
               b.set(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_ACTIVATION_IMPULSE, -1) == SWOFTY_ASSET_INVALID &&
               b.set(SWOFTY_PROP_COUNT, SWOFTY_BREAKABLE_ROPE_LENGTH, 1) == SWOFTY_ASSET_INVALID,
           "values out of range and unknown props are refused");

    alignas(16) uint8_t rope[0x1b0] = {};
    pt::RopeMemo memo;
    auto rest = [&] { return reinterpret_cast<float *>(rope + pt::JOINT_REST); };
    *rest() = 0.3f;
    expect(!pt::apply_rope(b, reinterpret_cast<uintptr_t>(rope), memo) && *rest() == 0.3f, "an unset rope keeps its length");
    expect(b.set(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_ROPE_LENGTH, 0.8f) == SWOFTY_ASSET_OK &&
               pt::apply_rope(b, reinterpret_cast<uintptr_t>(rope), memo) && near(*rest(), 0.8f),
           "a TecPro rope takes the set length");
    *rest() = 1.0f;
    expect(!pt::apply_rope(b, reinterpret_cast<uintptr_t>(rope), memo) && *rest() == 1.0f,
           "a tyre wall rope is left when only TecPro is set");
    *rest() = 0.7f;
    expect(!pt::apply_rope(b, reinterpret_cast<uintptr_t>(rope), memo) && *rest() == 0.7f, "an unknown rope is left");
    pt::RopeMemo loop;
    alignas(16) uint8_t reused[0x1b0] = {};
    *reinterpret_cast<float *>(reused + pt::JOINT_REST) = 0.3f;
    b.set(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_ROPE_LENGTH, 1.0f);
    b.set(SWOFTY_PROP_TYRE_WALL, SWOFTY_BREAKABLE_ROPE_LENGTH, 2.0f);
    pt::apply_rope(b, reinterpret_cast<uintptr_t>(reused), loop);
    pt::apply_rope(b, reinterpret_cast<uintptr_t>(reused), loop);
    expect(near(*reinterpret_cast<float *>(reused + pt::JOINT_REST), 1.0f),
           "a reused descriptor keeps the TecPro length the core wrote, even when it equals the tyre stock");
    b.set(SWOFTY_PROP_TYRE_WALL, SWOFTY_BREAKABLE_ROPE_LENGTH, 0);
    expect(b.set(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_ROPE_LENGTH, 0) == SWOFTY_ASSET_OK &&
               near(b.get(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_ROPE_LENGTH), 0.3f),
           "0 puts the stock length back");

    alignas(16) uint8_t chain[0x1b0] = {};
    auto f = [&](uintptr_t at) { return reinterpret_cast<float *>(chain + at); };
    const float lo[3] = {-0.1f, -0.05f, -0.05f}, hi[3] = {0.1f, 0.05f, 0.05f};
    std::memcpy(f(pt::JOINT_LIMIT_LO), lo, sizeof lo);
    std::memcpy(f(pt::JOINT_LIMIT_HI), hi, sizeof hi);
    *f(pt::JOINT_ROTATION) = 0.2f;
    *f(pt::JOINT_ROTATION_K) = 1000;
    *f(pt::JOINT_TWIST) = 0.1f;
    *f(pt::JOINT_TWIST_K) = 500;
    expect(!pt::apply_chain(b, reinterpret_cast<uintptr_t>(chain)) && *f(pt::JOINT_ROTATION) == 0.2f, "an unset chain is left");
    b.set(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_CHAIN_LINEAR_SCALE, 2);
    b.set(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_CHAIN_STIFFNESS_SCALE, 0.5f);
    expect(pt::apply_chain(b, reinterpret_cast<uintptr_t>(chain)) && near(f(pt::JOINT_LIMIT_LO)[0], -0.2f) &&
               near(f(pt::JOINT_LIMIT_HI)[2], 0.1f) && near(*f(pt::JOINT_ROTATION), 0.2f) &&
               near(*f(pt::JOINT_ROTATION_K), 500) && near(*f(pt::JOINT_TWIST_K), 250),
           "the chain scales its limits and stiffness, and only what is set");

    alignas(16) uint8_t comp[0x100] = {};
    const char *name = "props/tecpro_wall";
    std::memcpy(comp + pt::BREAKABLE_NAME, &name, sizeof name);
    *reinterpret_cast<float *>(comp + pt::BREAKABLE_ACTIVATION) = 200;
    auto name_of = [](uintptr_t at) { return *reinterpret_cast<const char *const *>(at); };
    b.set(SWOFTY_PROP_TECPRO, SWOFTY_BREAKABLE_ACTIVATION_IMPULSE, 1500);
    expect(pt::apply_activation(b, reinterpret_cast<uintptr_t>(comp), name_of) &&
               *reinterpret_cast<float *>(comp + pt::BREAKABLE_ACTIVATION) == 1500,
           "a TecPro prop takes the set activation impulse");
    name = "props/cone";
    std::memcpy(comp + pt::BREAKABLE_NAME, &name, sizeof name);
    *reinterpret_cast<float *>(comp + pt::BREAKABLE_ACTIVATION) = 50;
    expect(!pt::apply_activation(b, reinterpret_cast<uintptr_t>(comp), name_of) &&
               *reinterpret_cast<float *>(comp + pt::BREAKABLE_ACTIVATION) == 50,
           "another prop keeps its impulse");
}

static void test_vfx()
{
    alignas(16) static uint8_t car[pt::CAR_LISTENERS + pt::LISTENER_SLOTS * pt::LISTENER_STRIDE] = {};
    alignas(16) static uint8_t mgr[0x600] = {}, module[0x140] = {}, other_mgr[0x10] = {};
    const uintptr_t on_contact = 0x144705380, other = 0x140001000, ctx = reinterpret_cast<uintptr_t>(mgr);
    uintptr_t module_at = reinterpret_cast<uintptr_t>(module);
    std::memcpy(car + pt::CAR_MODULE, &module_at, 8);
    std::memcpy(module + pt::MODULE_VFX, &ctx, 8);
    auto slot = [&](uint32_t i) { return reinterpret_cast<uintptr_t *>(car + pt::CAR_LISTENERS + i * pt::LISTENER_STRIDE); };
    slot(0)[0] = other;
    slot(0)[1] = 0x1234;
    slot(3)[0] = on_contact;
    slot(3)[1] = ctx;
    expect(pt::vfx_manager(reinterpret_cast<uintptr_t>(car), on_contact, reader()) == ctx,
           "the manager is the module's and the effects listener's context");
    uintptr_t elsewhere = reinterpret_cast<uintptr_t>(other_mgr);
    std::memcpy(module + pt::MODULE_VFX, &elsewhere, 8);
    expect(!pt::vfx_manager(reinterpret_cast<uintptr_t>(car), on_contact, reader()),
           "a module and a listener that disagree give no manager");
    std::memcpy(module + pt::MODULE_VFX, &ctx, 8);
    expect(!pt::vfx_manager(reinterpret_cast<uintptr_t>(car), 0x140002000, reader()) && !pt::vfx_manager(0, on_contact, reader()),
           "no listener, no manager");
    expect(pt::VFX_FIELDS[SWOFTY_COLLISION_VFX_SCRAPE_SPEED] == 0x5a0 &&
               pt::VFX_FIELDS[SWOFTY_COLLISION_VFX_IMPACT_COOLDOWN] == 0x5a4,
           "the thresholds sit at +0x5a0 and +0x5a4");
    expect(pt::vfx_valid(SWOFTY_COLLISION_VFX_SCRAPE_SPEED, 3) && !pt::vfx_valid(SWOFTY_COLLISION_VFX_IMPACT_COOLDOWN, -1) &&
               !pt::vfx_valid(SWOFTY_COLLISION_VFX_FIELD_COUNT, 1) && !pt::vfx_valid(SWOFTY_COLLISION_VFX_SCRAPE_SPEED, NAN),
           "threshold values are range checked");
}

static int g_available = 1;
static float g_value = 0;
static uint32_t g_code = 0, g_field = 0;

static int fake_available() { return g_available; }
static int fake_material_get(uint32_t code, uint32_t, float *v)
{
    *v = code == ph::material("BARR") ? 0.4f : 0;
    return code == ph::material("BARR") ? SWOFTY_ASSET_OK : SWOFTY_ASSET_INVALID;
}
static int fake_material_set(uint32_t code, uint32_t field, float v)
{
    g_code = code, g_field = field, g_value = v;
    return SWOFTY_ASSET_OK;
}
static int fake_material_reset(uint32_t) { return SWOFTY_ASSET_LATE; }
static int fake_breakable_get(uint32_t, uint32_t, float *v)
{
    *v = 200;
    return SWOFTY_ASSET_OK;
}
static int fake_breakable_set(uint32_t prop, uint32_t field, float v)
{
    g_code = prop, g_field = field, g_value = v;
    return SWOFTY_ASSET_OK;
}
static int fake_vfx_get(uint32_t, float *) { return SWOFTY_ASSET_LATE; }
static int fake_vfx_set(uint32_t, float) { return SWOFTY_ASSET_UNAVAILABLE; }

static void test_sdk()
{
    expect(!ph::available() && !ph::get(ph::material("BARR"), ph::MaterialField::friction) &&
               ph::set(ph::Prop::tecpro, ph::BreakableField::rope_length, 1) == ph::Result::unavailable,
           "no core table: unavailable");
    SwoftyPhysicsOps ops{SWOFTY_PHYSICS_OPS_VERSION, fake_available,      fake_material_get,
                         fake_material_set,          fake_material_reset, fake_breakable_get,
                         fake_breakable_set,         fake_vfx_get,        fake_vfx_set};
    ph::set_table(&ops);
    auto friction = ph::get(ph::material("BARR"), ph::MaterialField::friction);
    expect(ph::available() && friction && near(*friction, 0.4f), "a material field reads through the table");
    expect(!ph::get(ph::material("NONE"), ph::MaterialField::friction), "an unknown code reads empty");
    expect(ph::set(ph::material("TECP"), ph::MaterialField::soft_k_min, 1e4f) == ph::Result::ok &&
               g_code == ph::material("TECP") && g_field == SWOFTY_MATERIAL_SOFT_K_MIN && g_value == 1e4f,
           "a material write passes code, field and value");
    expect(ph::reset(ph::material("TECP")) == ph::Result::late, "reset passes the core's answer");
    expect(ph::set(ph::Prop::tyre_wall, ph::BreakableField::activation_impulse, 900) == ph::Result::ok &&
               g_code == SWOFTY_PROP_TYRE_WALL && g_field == SWOFTY_BREAKABLE_ACTIVATION_IMPULSE && g_value == 900,
           "a breakable write passes prop, field and value");
    expect(ph::get(ph::Prop::tecpro, ph::BreakableField::activation_impulse) == 200.0f, "a breakable value reads");
    expect(!ph::get(ph::CollisionVfx::scrape_speed) &&
               ph::set(ph::CollisionVfx::impact_cooldown, 0.5f) == ph::Result::unavailable,
           "effect thresholds pass the core's answers");
    g_available = 0;
    expect(!ph::available() && ph::set(ph::material("TECP"), ph::MaterialField::friction, 1) == ph::Result::unavailable,
           "a table whose parts are all off is unavailable");
    ph::set_table(nullptr);
}

int main()
{
    test_writes();
    test_library();
    test_library_chain();
    test_pair();
    test_breakables();
    test_vfx();
    test_sdk();
    std::printf("%s\n", failed ? "physics_tuning: FAILED" : "physics_tuning: all passed");
    return failed ? 1 : 0;
}
