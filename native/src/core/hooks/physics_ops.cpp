#include "core/runtime/build.hpp"
#include "core/runtime/loader/core_sets.hpp"
#include "core/runtime/runtime.hpp"
#include "core/runtime/stage.hpp"

#include <swofty/mem.hpp>
#include <swofty/mixin.hpp>

#include <atomic>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "core/hooks/car_contacts_logic.hpp"
#include "core/hooks/physics_tuning_logic.hpp"
#include "core/live/live_car_logic.hpp"

// Car contacts and physics tuning (SwoftyCoreContactOps, SwoftyCorePhysicsOps; car_contacts_logic.hpp,
// physics_tuning_logic.hpp). One core set, offered once the code is ready, holds only the mixins whose KB rows are all
// ready; every other part answers SWOFTY_ASSET_UNAVAILABLE and logs once what it needs.

namespace {

namespace mem = swofty::mem;
namespace cc = swofty_core::hooks::car_contacts;
namespace pt = swofty_core::hooks::physics_tuning;

constexpr const char *SET = "physics operations";
constexpr uint32_t MAX_CARS = 64;

// A row is ready once it has an independent agree verify row (re/PROTOCOL.md section 5). Flip one here after the
// verify agent has recorded it.
struct Row {
    const char *name;
    bool ready;
};

constexpr Row ROWS[] = {
    {"site_Car_ContactModify_Exit", true},
    {"g_Car_Contact_LastRecord", false},
    {"CarContactRecord.fields", false},
    {"CarGeom.body", false},
    {"CarGeom.car", false},
    {"Ne_PhysUpdateStage_FinishStepNotifyBodies", true},
    {"Ne_PhysBody_ApplyImpulse", false},
    {"Ne_PhysMaterial_CombinePair", false},
    {"PhysicsMaterialLibrary.records", false},
    {"site_Game_Breakable_RopeJointCreate_A", false},
    {"site_Game_Breakable_RopeJointCreate_B", false},
    {"site_Game_Breakable_ChainJointCreate", false},
    {"PhysJointDesc.chain_limits", false},
    {"Game_Breakable_ParseActivation.proto", false},
    {"Car_CollisionVfx_OnContact", false},
    {"CarCollisionVfx.thresholds", false},
};

bool ready(const char *name)
{
    for (const Row &r : ROWS)
        if (!std::strcmp(r.name, name))
            return r.ready;
    return false;
}

// Whether every row of a part is ready and every binding it calls or hooks resolves; logs what is missing once.
template <size_t N> bool part(const char *what, const char *const (&rows)[N], std::initializer_list<const char *> binds = {})
{
    std::string missing;
    for (const char *r : rows)
        if (!ready(r))
            missing += missing.empty() ? r : std::string(", ") + r;
    for (const char *b : binds)
        if (!swofty::api->resolve(b))
            missing += (missing.empty() ? "" : ", ") + std::string(b) + " (does not resolve)";
    if (!missing.empty())
        swofty::log("[physics] %s off: needs %s", what, missing.c_str());
    return missing.empty();
}

auto reader()
{
    return [](uintptr_t at, void *out, size_t n) {
        if (!mem::readable(at, n))
            return false;
        std::memcpy(out, reinterpret_cast<const void *>(at), n);
        return true;
    };
}

std::atomic<bool> g_contacts{false}, g_impulses{false}, g_materials{false}, g_ropes{false}, g_chain{false}, g_activation{false},
    g_vfx{false};
uintptr_t g_last_slot = 0, g_vehicle_table = 0, g_vehicle_count = 0, g_vfx_listener = 0;

constinit cc::Sinks g_sinks;
constinit cc::ImpulseQueue<cc::QUEUE_SLOTS> g_queue;
constinit pt::Breakables g_breakables;

using ApplyImpulse = void(void *, const float *, const float *);
ApplyImpulse *g_apply = nullptr;

const cc::Layout &contact_layout()
{
    static const cc::Layout layout = [] {
        cc::Layout l;
        l.body.hops[0] = 0x108;
        l.body.count = 1;
        const uintptr_t car[] = {0x150, 0x18, 0x108, 0x458, 0x8};
        for (uintptr_t h : car)
            l.car.hops[l.car.count++] = h;
        return l;
    }();
    return layout;
}

thread_local uintptr_t t_last_record = 0;

// rsi is the record on every path but the first early out, which skips a record the function saw last; the
// last-record slot holds rsi on the others. A record seen last on this thread is skipped, as the game skips it.
void contact_exit(SwoftyContext *c)
{
    if (!g_sinks.any())
        return;
    uintptr_t record = c->rsi, last = 0;
    if (!record || record == t_last_record || !mem::read(g_last_slot, last) || last != record)
        return;
    t_last_record = record;
    SwoftyWorldContact contact;
    if (cc::decode(record, contact_layout(), reader(), contact))
        g_sinks.fire(contact);
}

uintptr_t car_in_slot(uint32_t car)
{
    uint32_t n = 0;
    uintptr_t live = 0;
    if (!g_vehicle_table || !g_vehicle_count || !mem::read(g_vehicle_count, n) || car >= n ||
        !mem::read(g_vehicle_table + 8 * uintptr_t(car), live))
        return 0;
    return live;
}

using FinishStep = void(void *);
FinishStep *g_finish_step = nullptr;

void finish_step(void *stage)
{
    g_finish_step(stage);
    if (!g_impulses.load(std::memory_order_relaxed))
        return;
    g_queue.drain([](const cc::Impulse &v) { cc::apply(v, reader(), car_in_slot, g_apply); });
}

std::atomic<bool> g_soft_written{false};

// The library Ne_Phys_ParseMaterials fills; found once its location rows are ready.
pt::Library g_library;
pt::Stock g_stock;
std::atomic<int> g_material_writer{0};

bool read_material(uintptr_t rec, pt::Material &m)
{
    return reader()(rec, &m.code, sizeof m.code) && reader()(rec + pt::MATERIAL_FIELDS, m.f, sizeof m.f);
}

int material_record(uint32_t code, uintptr_t &rec)
{
    if (!g_materials.load(std::memory_order_relaxed))
        return SWOFTY_ASSET_UNAVAILABLE;
    if (!g_library.records)
        return SWOFTY_ASSET_LATE;
    rec = pt::find(g_library, code, reader());
    return rec ? SWOFTY_ASSET_OK : SWOFTY_ASSET_INVALID;
}

// One writer at a time keeps the stock copy whole; a contended call answers late rather than wait.
struct Writer {
    bool held = false;
    Writer()
    {
        int free = 0;
        held = g_material_writer.compare_exchange_strong(free, 1, std::memory_order_acquire);
    }
    ~Writer()
    {
        if (held)
            g_material_writer.store(0, std::memory_order_release);
    }
};

int material_get(uint32_t code, uint32_t field, float *value)
{
    uintptr_t rec = 0;
    if (int r = material_record(code, rec))
        return r;
    pt::Material m;
    if (field >= pt::MATERIAL_FIELD_COUNT || !value || !read_material(rec, m))
        return SWOFTY_ASSET_INVALID;
    *value = m.f[field];
    return SWOFTY_ASSET_OK;
}

int material_set(uint32_t code, uint32_t field, float value)
{
    uintptr_t rec = 0;
    if (int r = material_record(code, rec))
        return r;
    Writer w;
    if (!w.held)
        return SWOFTY_ASSET_LATE;
    pt::Material now, next;
    if (!read_material(rec, now))
        return SWOFTY_ASSET_INVALID;
    if (int r = pt::check_write(now, field, value, next))
        return r;
    if (!g_stock.keep(now))
        return SWOFTY_REFUSED;
    if (pt::soft(next))
        g_soft_written.store(true, std::memory_order_relaxed);
    *reinterpret_cast<float *>(rec + pt::field_offset(field)) = value;
    return SWOFTY_ASSET_OK;
}

int material_reset(uint32_t code)
{
    uintptr_t rec = 0;
    if (int r = material_record(code, rec))
        return r;
    Writer w;
    if (!w.held)
        return SWOFTY_ASSET_LATE;
    if (const pt::Material *stock = g_stock.get(code))
        std::memcpy(reinterpret_cast<void *>(rec + pt::MATERIAL_FIELDS), stock->f, sizeof stock->f);
    return SWOFTY_ASSET_OK;
}

bool breakable_part_on(uint32_t field)
{
    if (field == SWOFTY_BREAKABLE_ACTIVATION_IMPULSE)
        return g_activation.load(std::memory_order_relaxed);
    if (field == SWOFTY_BREAKABLE_ROPE_LENGTH)
        return g_ropes.load(std::memory_order_relaxed);
    return g_chain.load(std::memory_order_relaxed);
}

int breakable_get(uint32_t prop, uint32_t field, float *value)
{
    if (prop >= SWOFTY_PROP_COUNT || field >= SWOFTY_BREAKABLE_FIELD_COUNT || !value)
        return SWOFTY_ASSET_INVALID;
    if (!breakable_part_on(field))
        return SWOFTY_ASSET_UNAVAILABLE;
    *value = g_breakables.get(prop, field);
    return SWOFTY_ASSET_OK;
}

int breakable_set(uint32_t prop, uint32_t field, float value)
{
    if (field < SWOFTY_BREAKABLE_FIELD_COUNT && !breakable_part_on(field))
        return SWOFTY_ASSET_UNAVAILABLE;
    return g_breakables.set(prop, field, value);
}

uintptr_t vfx_manager()
{
    uint32_t n = 0;
    if (!g_vehicle_count || !mem::read(g_vehicle_count, n))
        return 0;
    for (uint32_t i = 0; i < n && i < MAX_CARS; i++)
        if (uintptr_t mgr = pt::vfx_manager(car_in_slot(i), g_vfx_listener, reader()))
            return mgr;
    return 0;
}

int collision_vfx_get(uint32_t field, float *value)
{
    if (!g_vfx.load(std::memory_order_relaxed))
        return SWOFTY_ASSET_UNAVAILABLE;
    if (field >= SWOFTY_COLLISION_VFX_FIELD_COUNT || !value)
        return SWOFTY_ASSET_INVALID;
    uintptr_t mgr = vfx_manager();
    if (!mgr)
        return SWOFTY_ASSET_LATE;
    return mem::read(mgr + pt::VFX_FIELDS[field], *value) ? SWOFTY_ASSET_OK : SWOFTY_ASSET_LATE;
}

int collision_vfx_set(uint32_t field, float value)
{
    if (!g_vfx.load(std::memory_order_relaxed))
        return SWOFTY_ASSET_UNAVAILABLE;
    if (!pt::vfx_valid(field, value))
        return SWOFTY_ASSET_INVALID;
    uintptr_t mgr = vfx_manager();
    if (!mgr || !mem::readable(mgr + pt::VFX_FIELDS[field], sizeof value))
        return SWOFTY_ASSET_LATE;
    *reinterpret_cast<float *>(mgr + pt::VFX_FIELDS[field]) = value;
    return SWOFTY_ASSET_OK;
}

int contacts_available() { return g_contacts.load(std::memory_order_relaxed) || g_impulses.load(std::memory_order_relaxed); }

int subscribe(const char *owner, SwoftyWorldContactFn fn, void *ctx, uint32_t *token)
{
    if (!g_contacts.load(std::memory_order_relaxed))
        return SWOFTY_ASSET_UNAVAILABLE;
    int r = g_sinks.add(fn, ctx, token);
    swofty::log("[physics] %s %s world contacts", owner ? owner : "?",
                r == SWOFTY_ASSET_OK ? "subscribed to" : "was refused (8 subscribers already) for");
    return r;
}

int unsubscribe(uint32_t token) { return g_sinks.remove(token); }

int add_impulse(uint32_t car, const void *handle, const float *impulse, const float *point)
{
    if (!g_impulses.load(std::memory_order_relaxed))
        return SWOFTY_ASSET_UNAVAILABLE;
    if (!impulse || !point || !cc::sane(impulse, point))
        return SWOFTY_ASSET_INVALID;
    cc::Impulse v;
    std::memcpy(v.j, impulse, 3 * sizeof(float));
    std::memcpy(v.p, point, 3 * sizeof(float));
    v.car = car;
    v.handle = const_cast<void *>(handle);
    return g_queue.push(v) ? int(SWOFTY_ASSET_OK) : int(SWOFTY_REFUSED);
}

int physics_available()
{
    return g_materials.load(std::memory_order_relaxed) || g_ropes.load(std::memory_order_relaxed) ||
           g_chain.load(std::memory_order_relaxed) || g_activation.load(std::memory_order_relaxed) ||
           g_vfx.load(std::memory_order_relaxed);
}

const SwoftyContactOps g_contact_ops{SWOFTY_CONTACT_OPS_VERSION, contacts_available, subscribe, unsubscribe, add_impulse};
const SwoftyPhysicsOps g_physics_ops{
    SWOFTY_PHYSICS_OPS_VERSION, physics_available, material_get, material_set, material_reset, breakable_get, breakable_set,
    collision_vfx_get,          collision_vfx_set};

bool g_offered = false;
std::vector<std::atomic<bool> *> g_pending;

constexpr const char *CONTACT_ROWS[] = {"site_Car_ContactModify_Exit", "g_Car_Contact_LastRecord", "CarContactRecord.fields",
                                        "CarGeom.body", "CarGeom.car"};
constexpr const char *IMPULSE_ROWS[] = {"Ne_PhysUpdateStage_FinishStepNotifyBodies", "Ne_PhysBody_ApplyImpulse"};
constexpr const char *MATERIAL_ROWS[] = {"Ne_PhysMaterial_CombinePair", "PhysicsMaterialLibrary.records"};
constexpr const char *ROPE_ROWS[] = {"site_Game_Breakable_RopeJointCreate_A", "site_Game_Breakable_RopeJointCreate_B"};
constexpr const char *CHAIN_ROWS[] = {"site_Game_Breakable_ChainJointCreate", "PhysJointDesc.chain_limits"};
constexpr const char *ACTIVATION_ROWS[] = {"Game_Breakable_ParseActivation.proto"};
constexpr const char *VFX_ROWS[] = {"Car_CollisionVfx_OnContact", "CarCollisionVfx.thresholds"};

}

namespace runtime {

static std::vector<CoreMixins> physics_mixins()
{
    std::vector<CoreMixins> out;
    if (g_offered || !code_ready())
        return out;
    g_offered = true;
    bool cars = build_proof::proven_on(live_car::CAR_TABLE, running_build());
    if (cars) {
        g_vehicle_table = swofty::api->resolve("g_Sess_VehicleTable");
        g_vehicle_count = swofty::api->resolve("g_Sess_VehicleCount");
    } else
        swofty::log(
            "[physics] contacts, impulses and collision effect thresholds off: the vehicle table is not proven on this build");
    std::vector<SwoftyMixin> mixins;
    if (cars && part("world contacts", CONTACT_ROWS, {"site_Car_ContactModify_Exit", "g_Car_Contact_LastRecord"})) {
        g_last_slot = swofty::api->resolve("g_Car_Contact_LastRecord");
        mixins.push_back({"site_Car_ContactModify_Exit", SWOFTY_MIXIN_SITE, 100, (void *)&contact_exit, nullptr});
        g_pending.push_back(&g_contacts);
    }
    if (cars && part("car impulses", IMPULSE_ROWS, {"Ne_PhysUpdateStage_FinishStepNotifyBodies", "Ne_PhysBody_ApplyImpulse"})) {
        g_apply = reinterpret_cast<ApplyImpulse *>(swofty::api->resolve("Ne_PhysBody_ApplyImpulse"));
        mixins.push_back(
            {"Ne_PhysUpdateStage_FinishStepNotifyBodies", SWOFTY_MIXIN_WRAP, 90, (void *)&finish_step, (void **)&g_finish_step});
        g_pending.push_back(&g_impulses);
    }
    // Waiting on bindings the lead attaches (re/bindings): Ne_PhysMaterial_CombinePair (the pair softness fix,
    // physics_tuning::fix_pair_softness), site_Game_Breakable_RopeJointCreate_A/_B (apply_rope) and
    // site_Game_Breakable_ChainJointCreate (apply_chain).
    part("physics materials", MATERIAL_ROWS, {"Ne_PhysMaterial_CombinePair"});
    part("breakable prop ropes", ROPE_ROWS, {"site_Game_Breakable_RopeJointCreate_A", "site_Game_Breakable_RopeJointCreate_B"});
    part("breakable prop chains", CHAIN_ROWS, {"site_Game_Breakable_ChainJointCreate"});
    part("breakable prop activation impulse", ACTIVATION_ROWS, {"Game_Breakable_ParseActivation"});
    if (cars && part("collision effect thresholds", VFX_ROWS, {"Car_CollisionVfx_OnContact"})) {
        g_vfx_listener = swofty::api->resolve("Car_CollisionVfx_OnContact");
        g_vfx = true;
    }
    if (!mixins.empty())
        out.push_back({SET, std::move(mixins)});
    return out;
}

static void physics_commit()
{
    if (!g_offered || g_pending.empty())
        return;
    bool live = core_mixins_active(SET);
    for (std::atomic<bool> *on : g_pending)
        on->store(live, std::memory_order_relaxed);
    g_pending.clear();
    swofty::log("[physics] physics operations %s", live ? "armed" : "did not install (see the [core] lines)");
}

static loader::FunctionSet physics_core_set{loader::CoreSetId::physics_ops, physics_mixins, physics_commit};

}

extern "C" __declspec(dllexport) const SwoftyContactOps *SwoftyCoreContactOps(void) { return &g_contact_ops; }
extern "C" __declspec(dllexport) const SwoftyPhysicsOps *SwoftyCorePhysicsOps(void) { return &g_physics_ops; }
