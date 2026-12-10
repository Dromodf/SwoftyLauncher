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

#include <cstdint>
#include <mutex>

// Terminal damage records past the game's 27 (re/bindings/car/site_Car_TerminalDamage_RecordAppend.json;
// F1_25.exe+0x2f15e13 on the KB build).
//
// site_Car_TerminalDamage_RecordAppend is the test rax, rax in Car_TyreDamageMonitor_Update that decides whether the
// vehicle id in bpl gets a record: rax is its damage component (0 skips it), rsi the system, and the append after the
// je writes at the record count with no capacity check (terminal_damage_logic.hpp). Once the game holds 27 records the
// guard sets rax to 0, so the game takes its own skip to the next vehicle and its records and count stay as they are,
// and keeps the record of an AI car in the core. A human car past the 27th, or a car the core cannot tell (the vehicle
// table or CarLive's is_ai not proven on this build, or the car not in the table), gets no record and a log line.
//
// SWOFTY_TERMINAL_DAMAGE_RECORDS=0 turns it off; with more than 27 vehicles the game then writes past its records.

namespace {

namespace guards = swofty_core::guards;
namespace mem = swofty::mem;
namespace td = runtime::terminal_damage;

constexpr const char *MIXIN = "swofty_core.dll (terminal damage records)";
constexpr const char *SITE = "site_Car_TerminalDamage_RecordAppend";
constexpr uintptr_t CAR_VEHICLE_ID = 0xe8, CAR_IS_AI = 0x124;
constexpr int LOG_FIRST = 8;

bool cars_known = false;
uintptr_t vehicle_table = 0, vehicle_count = 0;

std::mutex lock;
td::Table table;
guards::LogFirst<LOG_FIRST> kept{"records kept"};
guards::LogFirst<LOG_FIRST> refused{"refusals"};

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

void record_append(SwoftyContext *c)
{
    uint64_t system = c->rsi, count = 0;
    if (!system || !mem::read(system + td::COUNT, count))
        return;
    uint8_t vehicle = uint8_t(c->rbp);
    std::lock_guard<std::mutex> g(lock);
    if (count == 0)
        table.rebuild(system);
    if (!c->rax || count < td::GAME_RECORDS)
        return;
    td::Driver driver = driver_of(vehicle);
    if (td::append(count, vehicle, driver) == td::Append::core) {
        table.put(system, vehicle, c->rax);
        c->rax = 0;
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
                            .on_armed = &armed,
                        }};

}
