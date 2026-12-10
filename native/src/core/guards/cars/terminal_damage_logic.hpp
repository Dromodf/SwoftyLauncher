#pragma once

#include "core/capacity/capacity.hpp"

#include <array>
#include <bitset>
#include <cstdint>
#include <cstring>

// The terminal damage records of vehicles past the game's 27 (terminal_damage.cpp). No Windows or game code, so the
// host unit test includes it.
//
// The VehicleTerminalDamageSystem (0xfa0 bytes) keeps one 0x70-byte record per vehicle at +0x50, indexed by vehicle
// id, and their count, a qword, at +0xc20: room for 27. Car_TyreDamageMonitor_Update (KB 0x142f15ce0) rebuilds them
// when the vehicles are deserialised: it zeroes the count and appends a record for each vehicle id in turn with no
// capacity check, so a 28th record lands on the count and the fields after it, and the 36th runs past the block.
// Car_TerminalDamage_UpdateVehicle and every other reader check the id against the count first, so a vehicle with no
// record is one the game leaves alone.
//
// From the 28th on, the guard skips the game's append and keeps the record here instead, for AI cars only: human cars
// hold vehicle ids 0 to 26 (lanes/COMMON.md), and a human car past them, or a car the core cannot tell, gets no record.
namespace runtime::terminal_damage {

inline constexpr uintptr_t RECORDS = 0x50, RECORD = 0x70, COUNT = 0xc20, SYSTEM_SIZE = 0xfa0;
inline constexpr uint32_t GAME_RECORDS = (COUNT - RECORDS) / RECORD;
static_assert(GAME_RECORDS == 27);
inline constexpr uintptr_t RECORD_VEHICLE = 0x00, RECORD_COMPONENT = 0x08, RECORD_STATE = 0x68, RECORD_TIMER = 0x6c;
inline constexpr uint32_t VEHICLES = swofty_core::capacity::VEHICLES;

enum class Driver : uint8_t { ai, human, unknown };

enum class Append : uint8_t {
    // The game appends it: it still has room.
    game,
    // The core keeps it.
    core,
    // Nobody keeps it.
    refused,
};

constexpr Append append(uint64_t count, uint8_t vehicle, Driver driver, uint32_t held = GAME_RECORDS)
{
    if (count < held)
        return Append::game;
    if (vehicle >= VEHICLES || driver != Driver::ai)
        return Append::refused;
    return Append::core;
}

// With the capacity plan (capacity/plans_terminal_damage.cpp) the records past the 27th live in the system's extension,
// and its header holds the full count: the total after an append, given the game's count and the total before it. The
// game's own append makes the total its new count; the core's goes to extension slot `total` and adds one.
constexpr uint64_t total_after(Append a, uint64_t count, uint64_t total)
{
    return a == Append::game ? count + 1 : a == Append::core ? total + 1 : total;
}

// Whether Car_TerminalDamage_UpdateVehicle may post MessageVehicleTerminallyDamaged for a vehicle: its subscribers
// index tables of the game's 27 vehicles with no bound (the safety car logic graph handler stores at VehicleHelperSystem
// +0xa0 + id * 8), so a vehicle past them gets none until each subscriber holds VEHICLES.
constexpr bool posts_message(uint32_t vehicle) { return vehicle < GAME_RECORDS; }

using Record = std::array<uint8_t, RECORD>;

// A record as the game appends it: the vehicle id, its damage component, every part state and value 0, the state 0
// and the timer -1.
inline Record fresh(uint8_t vehicle, uint64_t component)
{
    Record r{};
    r[RECORD_VEHICLE] = vehicle;
    std::memcpy(&r[RECORD_COMPONENT], &component, sizeof component);
    const float none = -1.0f;
    std::memcpy(&r[RECORD_TIMER], &none, sizeof none);
    return r;
}

// The core's records: the vehicles past the game's 27 in the last rebuild of one system.
class Table {
public:
    void rebuild(uint64_t system)
    {
        system_ = system;
        held_.reset();
    }

    void put(uint64_t system, uint8_t vehicle, uint64_t component)
    {
        if (system != system_ || vehicle >= VEHICLES)
            return;
        records_[vehicle] = fresh(vehicle, component);
        held_.set(vehicle);
    }

    Record *find(uint64_t system, uint8_t vehicle)
    {
        return system && system == system_ && vehicle < VEHICLES && held_.test(vehicle) ? &records_[vehicle] : nullptr;
    }

    uint32_t held() const { return uint32_t(held_.count()); }

private:
    uint64_t system_ = 0;
    std::bitset<VEHICLES> held_;
    std::array<Record, VEHICLES> records_{};
};

}
