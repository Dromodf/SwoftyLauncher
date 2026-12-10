// Host-native unit test for the humans first guard's order (native/src/core/guards/session/humans_first_logic.hpp).
// Built and run by native/test/run_tests.sh humans_first.

#include "core/guards/session/humans_first_logic.hpp"

#include <cstdio>

namespace hf = runtime::humans_first;

static int failed = 0;

static void expect(bool ok, const char *what)
{
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        failed++;
}

int main()
{
    hf::Walk stock{.humans = 1, .ais = 21, .budget = 21, .human_after_ai = true};
    expect(hf::cars(stock) == 22, "a stock Grand Prix builds 22 cars");
    expect(hf::order(stock) == hf::Order::game, "a stock Grand Prix keeps the game's order");

    hf::Walk full = stock;
    full.ais = 59;
    full.budget = 59;
    expect(hf::cars(full) == 60, "a 60-car field builds 60 cars");
    expect(hf::order(full) == hf::Order::humans_first, "a 60-car field puts its human first");

    hf::Walk edge = stock;
    edge.ais = 26;
    edge.budget = 26;
    expect(hf::order(edge) == hf::Order::game, "27 cars keep the game's order");
    edge.ais = 27;
    edge.budget = 27;
    expect(hf::order(edge) == hf::Order::humans_first, "28 cars put the humans first");

    hf::Walk budgeted = full;
    budgeted.budget = 21;
    expect(hf::cars(budgeted) == 22 && hf::order(budgeted) == hf::Order::game,
           "entrants past the AI budget do not count as cars");
    budgeted.budget = -1;
    expect(hf::admitted_ais(budgeted.ais, budgeted.budget) == 0, "a negative budget admits no AI");

    hf::Walk first = full;
    first.human_after_ai = false;
    expect(hf::order(first) == hf::Order::game, "humans already ahead of every AI keep the game's order");

    hf::Walk coop = full;
    coop.humans = 2;
    expect(hf::cars(coop) == 61 && hf::order(coop) == hf::Order::humans_first, "two humans both go first");

    hf::Walk lan = full;
    lan.mp_mode = 1;
    expect(hf::order(lan) == hf::Order::room, "a LAN room keeps the game's order");
    lan.mp_mode = 2;
    expect(hf::order(lan) == hf::Order::room, "a crossplay room keeps the game's order");
    lan.mp_mode = 0;
    expect(hf::order(lan) == hf::Order::humans_first, "MP mode 0 (online or offline) reorders");

    hf::Walk forced = stock;
    forced.force = true;
    expect(hf::order(forced) == hf::Order::humans_first, "force reorders a stock field");
    forced.mp_mode = 1;
    expect(hf::order(forced) == hf::Order::room, "force does not reorder a room");

    hf::Walk alone = full;
    alone.humans = 0;
    expect(hf::order(alone) == hf::Order::game, "a field with no human keeps the game's order");

    expect(hf::pass_of(0x10) == 1 && hf::pass_of(0x11) == 1 && hf::pass_of(0x00) == 2 && hf::pass_of(0x01) == 2,
           "humans go in the first pass, the rest in the second");

    std::printf("%s\n", failed ? "FAILED" : "all passed");
    return failed ? 1 : 0;
}
