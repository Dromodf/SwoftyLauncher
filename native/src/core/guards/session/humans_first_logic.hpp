#pragma once

#include <cstddef>
#include <cstdint>

namespace runtime::humans_first {

// Entrant +0x4b: the flag the participant walk admits without the AI budget, set on a human's entrant.
constexpr uint8_t HUMAN = 0x10;

// The most cars a session holds while the stock readers of vehicle ids (UDP, the HUD, telemetry) take every one.
constexpr size_t STOCK_CARS = 27;

enum class Order { game, humans_first, room };

struct Walk {
    size_t humans = 0;
    size_t ais = 0;
    // The walk's AI budget register as it starts: min(entrants, budget) - 1, a signed count.
    int32_t budget = 0;
    // A human entrant comes after an AI entrant in the session's entrant vector.
    bool human_after_ai = false;
    // NetSub +0xd8 +0x750: 0 online (and offline), 1 LAN, 2 crossplay.
    uint8_t mp_mode = 0;
    // SWOFTY_HUMANS_FIRST=force: reorder at any field size (a measurement, never a default).
    bool force = false;
};

constexpr size_t admitted_ais(size_t ais, int32_t budget)
{
    return budget <= 0 ? 0 : ais < size_t(budget) ? ais : size_t(budget);
}

constexpr size_t cars(const Walk &w) { return w.humans + admitted_ais(w.ais, w.budget); }

constexpr bool in_room(uint8_t mp_mode) { return mp_mode == 1 || mp_mode == 2; }

// The order the walk builds the participants in: the game's, unless the session holds more than STOCK_CARS cars (or
// force) and a human would follow an AI; a LAN or crossplay room keeps the game's order, since every peer builds its
// own participants and a peer that did not reorder would give the same car another id.
constexpr Order order(const Walk &w)
{
    if (!w.humans || !w.ais || !w.human_after_ai)
        return Order::game;
    if (!w.force && cars(w) <= STOCK_CARS)
        return Order::game;
    return in_room(w.mp_mode) ? Order::room : Order::humans_first;
}

// The pass that builds an entrant: 1 the humans, 2 the AIs.
constexpr int pass_of(uint8_t flags) { return (flags & HUMAN) ? 1 : 2; }

}
