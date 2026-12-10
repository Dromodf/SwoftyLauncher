#include "core/capacity/plans_terminal_damage.hpp"

#include "core/capacity/relocate.hpp"
#include "core/guards/cars/terminal_damage_logic.hpp"
#include "core/guards/guard.hpp"
#include "core/runtime/loader/hook_install.hpp"

#include <swofty/mixin.hpp>

#include <safetyhook.hpp>

#include <atomic>
#include <cstdint>

// The terminal damage plan (lanes/COMMON.md item 11). The VehicleTerminalDamageSystem keeps one 0x70-byte record per
// vehicle at +0x50 and their count at +0xc20, room for 27 (guards/cars/terminal_damage_logic.hpp). The plan allocates
// it at its grown size (site_Car_TerminalDamage_SystemSize, mov edx, 0xfa0 in Game_GameConfig_AddAllSystems) and keeps
// the records of ids 27 to VEHICLES - 1 in an extension past the stock 0xfa0 bytes, with the full count in the
// extension's header. Its ready hook (site_Car_TerminalDamage_SystemReady, right after the allocation call) zeroes each
// new system's extension; the system has no singleton global, so the ready hook's owner lines are the census that it is
// first allocated after the plan applied.
//
// Car_TyreDamageMonitor_Update rebuilds the records: it zeroes the game's count on entry and appends one record per
// vehicle id. The plan's finish hooks its entry to start the extension over with it (records zeroed, total 0), and the
// terminal damage records guard (guards/cars/terminal_damage.cpp) keeps the total at each append and appends past the
// 27th into the extension. Car_TerminalDamage_UpdateVehicle reads the total and the extension once its count and index
// sites join the accessors. Nothing touches a system the ready hook did not zero (cap::ext::latest), and the plan is
// refused when the guard is turned off or its site does not resolve, since nothing would keep the total then.
//
// SWOFTY_CAP_TERMINAL_DAMAGE=0 turns it off; the guard then keeps the records past the 27th in the core, where the game
// does not read them.

namespace swofty_core::capacity::terminal_damage {

namespace {

namespace td = ::runtime::terminal_damage;

constexpr const char *WRITER = "Car_TyreDamageMonitor_Update";
constexpr const char *GUARD_SITE = "site_Car_TerminalDamage_RecordAppend";
constexpr const char *GUARD_ENV = "SWOFTY_TERMINAL_DAMAGE_RECORDS";

constexpr Extension EXTENSIONS[] = {{.name = "terminal damage records",
                                     .base = uint32_t(td::RECORDS),
                                     .stride = uint32_t(td::RECORD),
                                     .cap = td::GAME_RECORDS,
                                     .count = uint32_t(td::COUNT)}};

constexpr Accessor ACCESSORS[] = {
    {"site_Car_TerminalDamage_SystemSize", Field::imm, int64_t(td::SYSTEM_SIZE)},
};

constinit safetyhook::MidHook *reset_hook = nullptr;
constinit std::atomic<bool> unseen_logged = false;

void on_rebuild(safetyhook::Context &c)
{
    uint64_t system = c.rcx;
    if (!system)
        return;
    if (system != ext::latest(plan)) {
        if (!unseen_logged.exchange(true))
            swofty::log("[cap] terminal damage: the records of system 0x%llx are rebuilt, and the plan's ready hook did not "
                        "allocate it, so its extension is left alone",
                        (unsigned long long)system);
        return;
    }
    ext::clear(plan, EXT_RECORDS, system);
    ext::set_total(plan, EXT_RECORDS, system, 0);
}

bool keep_total(uint64_t, uint64_t)
{
    char value[16] = {};
    if (guards::env_off(GUARD_ENV, value)) {
        swofty::log("[cap] terminal damage: %s=%s turns off the records guard that keeps the extension's total", GUARD_ENV,
                    value);
        return false;
    }
    if (!swofty::api->resolve(GUARD_SITE)) {
        swofty::log("[cap] terminal damage: %s does not resolve, so no guard keeps the extension's total", GUARD_SITE);
        return false;
    }
    uint64_t at = swofty::api->resolve(WRITER);
    if (!at) {
        swofty::log("[cap] terminal damage: %s does not resolve", WRITER);
        return false;
    }
    auto *h = new safetyhook::MidHook;
    ::runtime::loader::Installed r = ::runtime::loader::install(*h, uintptr_t(at), WRITER, on_rebuild);
    if (!r) {
        swofty::log("[cap] terminal damage: %s", r.why.c_str());
        delete h;
        return false;
    }
    reset_hook = h;
    return true;
}

}

constinit const Plan plan{
    .name = "terminal damage",
    .env = "SWOFTY_CAP_TERMINAL_DAMAGE",
    .owner = Owner::heap("site_Car_TerminalDamage_SystemSize", uint32_t(td::SYSTEM_SIZE)),
    .moves = {},
    .accessors = ACCESSORS,
    .finish = keep_total,
    .extensions = EXTENSIONS,
    .ready = "site_Car_TerminalDamage_SystemReady",
};

}
