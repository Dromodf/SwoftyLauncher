#include "core/capacity/plans_terminal_damage.hpp"
#include "core/capacity/relocate.hpp"
#include "core/capacity/vehicle_table.hpp"
#include "core/guards/cars/terminal_damage_logic.hpp"
#include "core/guards/guard.hpp"
#include "core/guards/skips.hpp"
#include "core/live/live_car_logic.hpp"
#include "core/runtime/build.hpp"
#include "core/runtime/car_layout.hpp"
#include "core/runtime/runtime.hpp"

#include <windows.h>

#include <swofty/mem.hpp>
#include <swofty/mixin.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

// Terminal damage records past the game's 27 (re/bindings/car/site_Car_TerminalDamage_RecordAppend.json;
// F1_25.exe+0x2f15e13 on the KB build).
//
// site_Car_TerminalDamage_RecordAppend is the test rax, rax in Car_TyreDamageMonitor_Update that decides whether the
// vehicle id in bpl gets a record: rax is its damage component (0 skips it), rsi the system, and the append after the
// je writes at the record count with no capacity check (terminal_damage_logic.hpp). Once the game holds 27 records the
// guard sets rax to 0, so the game takes its own skip to the next vehicle and its records and count stay as they are,
// and keeps the record of an AI car: in the system's extension when the terminal damage capacity plan grew this system
// (capacity/plans_terminal_damage.cpp), where Car_TerminalDamage_UpdateVehicle reads it, else in the core. With the plan
// the guard also keeps the extension header's total: the game's count while the game appends, one more for each record
// in the extension. A human car past the 27th, or a car the core cannot tell (the vehicle table or CarLive's is_ai not
// proven on this build, or the car not in the table), gets no record and a log line.
//
// Its part, site_Car_TerminalDamage_MessageCheck (F1_25.exe+0x2f167d1 on the KB build), is the shr rdx, 4; cmp edx, ecx
// in Car_TerminalDamage_UpdateVehicle that posts MessageVehicleTerminallyDamaged for the record's vehicle (ecx) only
// when it is under the entry count (edx). The subscribers index tables of the game's 27 vehicles with no bound, so for
// a vehicle past them the part sets rdx to 0 and the message is not posted (logged once per car).
//
// SWOFTY_TERMINAL_DAMAGE_RECORDS=0 turns it off; with more than 27 vehicles the game then writes past its records.

namespace {

namespace guards = swofty_core::guards;
namespace mem = swofty::mem;
namespace td = runtime::terminal_damage;
namespace cap = swofty_core::capacity;
namespace tdp = swofty_core::capacity::terminal_damage;

constexpr const char *MIXIN = "swofty_core.dll (terminal damage records)";
constexpr const char *SITE = "site_Car_TerminalDamage_RecordAppend";
constexpr const char *MESSAGE_MIXIN = "swofty_core.dll (terminal damage messages)";
constexpr const char *MESSAGE = "site_Car_TerminalDamage_MessageCheck";
constexpr uintptr_t CAR_VEHICLE_ID = 0xe8, CAR_IS_AI = 0x124;
constexpr int LOG_FIRST = 8;

bool cars_known = false;
uintptr_t vehicle_table = 0, vehicle_count = 0;

std::mutex lock;
td::Table table;
guards::LogFirst<LOG_FIRST> kept{"records kept"};
guards::LogFirst<LOG_FIRST> refused{"refusals"};
std::array<std::atomic<bool>, 256> unposted{};

td::Driver driver_of(uint8_t vehicle)
{
    uint32_t n = 0;
    uintptr_t car = 0;
    uint8_t id = 0xff;
    uint32_t ai = 0;
    if (!cars_known || !mem::read(vehicle_count, n) || vehicle >= n || vehicle >= td::VEHICLES ||
        !mem::read(vehicle_table + 8 * uintptr_t(vehicle), car) || !car || !mem::read(car + CAR_VEHICLE_ID, id) ||
        id != vehicle || !mem::read(car + CAR_IS_AI, ai))
        return td::Driver::unknown;
    return ai ? td::Driver::ai : td::Driver::human;
}

const char *why(td::Driver d)
{
    switch (d) {
    case td::Driver::human:
        return "a human car (human cars hold vehicle ids 0 to 26)";
    case td::Driver::unknown:
        return "a car the core cannot tell from a human one";
    default:
        return "past the core's vehicles";
    }
}

bool extended(uint64_t system) { return cap::applied(tdp::plan) && system == cap::ext::latest(tdp::plan); }

bool put_extension(uint64_t system, uint8_t vehicle, uint64_t component, uint32_t held)
{
    uint64_t total = cap::ext::total(tdp::plan, tdp::EXT_RECORDS, system);
    bool past = total >= held && total < td::VEHICLES;
    void *at = past ? cap::ext::slot(tdp::plan, tdp::EXT_RECORDS, system, uint32_t(total)) : nullptr;
    if (!at)
        return false;
    td::Record r = td::fresh(vehicle, component);
    std::memcpy(at, r.data(), r.size());
    return cap::ext::set_total(tdp::plan, tdp::EXT_RECORDS, system, td::total_after(td::Append::core, td::GAME_RECORDS, total));
}

void record_append(SwoftyContext *c)
{
    uint64_t system = c->rsi, count = 0;
    if (!system || !mem::read(system + td::COUNT, count))
        return;
    uint8_t vehicle = uint8_t(c->rbp);
    std::lock_guard<std::mutex> g(lock);
    bool grown = extended(system);
    uint32_t held = grown ? tdp::records_cap() : td::GAME_RECORDS;
    if (count == 0)
        table.rebuild(system);
    if (!c->rax)
        return;
    if (count < held) {
        if (grown)
            cap::ext::set_total(tdp::plan, tdp::EXT_RECORDS, system, td::total_after(td::Append::game, count, 0));
        return;
    }
    td::Driver driver = driver_of(vehicle);
    if (td::append(count, vehicle, driver, held) == td::Append::core) {
        uint64_t component = c->rax;
        c->rax = 0;
        if (grown && put_extension(system, vehicle, component, held)) {
            if (auto line = kept.note())
                swofty::log("[damage] terminal damage: the game holds %llu records, so vehicle %u's goes to the system's "
                            "extension, which the game reads (#%d)%s",
                            (unsigned long long)count, unsigned(vehicle), line.n, line.tail);
            return;
        }
        table.put(system, vehicle, component);
        if (auto line = kept.note())
            swofty::log("[damage] terminal damage: the game holds %llu records, so the core keeps vehicle %u's (#%d)%s",
                        (unsigned long long)count, unsigned(vehicle), line.n, line.tail);
        return;
    }
    c->rax = 0;
    if (auto line = refused.note())
        swofty::log("[damage] terminal damage: the game holds %llu records and vehicle %u is %s, so it gets none (#%d)%s",
                    (unsigned long long)count, unsigned(vehicle), why(driver), line.n, line.tail);
}

void message_check(SwoftyContext *c)
{
    uint8_t vehicle = uint8_t(c->rcx);
    if (td::posts_message(vehicle))
        return;
    c->rdx = 0;
    if (!unposted[vehicle].exchange(true))
        swofty::log("[damage] terminal damage: vehicle %u is terminally damaged and its message is not posted, as the "
                    "game's subscribers hold 27 vehicles (logged once per car)",
                    unsigned(vehicle));
}

void armed()
{
    auto build = runtime::running_build();
    cars_known = runtime::build_proof::proven_on(live_car::CAR_TABLE, build) &&
                 runtime::build_proof::proven_on(runtime::car_layout::CAR_LIVE, build);
    if (cars_known && swofty::api) {
        swofty_core::capacity::VehicleTable t = swofty_core::capacity::live_vehicle_table();
        vehicle_table = t.table;
        vehicle_count = t.count;
    }
    cars_known = cars_known && vehicle_table && vehicle_count;
    if (!cars_known)
        swofty::log("[damage] terminal damage: the vehicle table or CarLive's is_ai is not proven or does not resolve on "
                    "this build, so no vehicle past the game's 27 records gets one");
}

guards::SiteGuard guard{guards::CoreSetId::terminal_damage,
                        {
                            .set = MIXIN,
                            .name = "[damage] terminal damage records",
                            .env = "SWOFTY_TERMINAL_DAMAGE_RECORDS",
                            .needs = {SITE},
                            .mixins = {{SITE, SWOFTY_MIXIN_SITE, 100, (void *)&record_append, nullptr}},
                            .armed = "past the game's 27 records the game appends none, and the core keeps AI cars' records",
                            .parts = {{
                                .set = MESSAGE_MIXIN,
                                .name = "[damage] terminal damage messages",
                                .needs = {MESSAGE},
                                .mixins = {{MESSAGE, SWOFTY_MIXIN_SITE, 100, (void *)&message_check, nullptr}},
                                .armed = "a vehicle past the game's 27 gets no terminally damaged message",
                            }},
                            .on_armed = &armed,
                        }};

}
