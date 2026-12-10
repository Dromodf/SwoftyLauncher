#include "core/guards/guard.hpp"
#include "core/runtime/runtime.hpp"

#include <windows.h>

#include "core/guards/session/humans_first_logic.hpp"

#include <swofty/mem.hpp>
#include <swofty/mixin.hpp>

#include <cstdint>
#include <cstdio>
#include <cstring>

// Humans first guard (re/bindings/game/site_Game_GameMode_BuildParticipantDescs_*.json).
//
// A session's vehicle ids are its participant indices: Game_GameMode_BuildParticipantDescs walks the game mode's
// entrant vector ([mode+0x2e0..+0x2e8), 0x88-byte entrants) in order, admits a human entrant (flag 0x10 at +0x4b)
// outright and an AI one while its AI budget lasts, writes each admitted entrant's participant index to its +0x82 and
// builds its participant desc, and the cars are made in that order, each taking the next vehicle id. A Grand Prix
// lists the human last, so in a field of 60 the player would be car 59, past what the stock readers of vehicle ids take
// (UDP and the HUD stop at 22 to 26).
//
// When the walk would build more than 27 cars, the guard walks the vector twice: at the walk's head
// (site_Game_GameMode_BuildParticipantDescs_EntrantHead) the first pass sends every AI entrant to the walk's own step
// (site_Game_GameMode_BuildParticipantDescs_EntrantNext), the path of an entrant that does not resolve, and at the
// walk's end (site_Game_GameMode_BuildParticipantDescs_EntrantsDone) the guard starts it again from the first entrant
// with the humans skipped. The humans take ids 0 and up; the AIs follow in the game's order and the AI budget admits
// the same AIs. A session of 27 cars or fewer keeps the game's order and its ids unchanged.
//
// Every peer of a LAN or crossplay room builds its own participants (the MP mode at [mode+0xf80] NetworkSubsystem
// +0xd8 +0x750, 1 or 2), so there the walk keeps the game's order and the guard logs that it did.
//
// SWOFTY_HUMANS_FIRST=0 turns it off; =force reorders at any field size, for a measurement only.

namespace {

namespace guards = swofty_core::guards;
namespace hf = runtime::humans_first;

constexpr const char *MIXIN = "swofty_core.dll (humans first guard)";
constexpr const char *HEAD = "site_Game_GameMode_BuildParticipantDescs_EntrantHead";
constexpr const char *NEXT = "site_Game_GameMode_BuildParticipantDescs_EntrantNext";
constexpr const char *DONE = "site_Game_GameMode_BuildParticipantDescs_EntrantsDone";

constexpr uintptr_t MODE_ENTRANTS = 0x2e0, MODE_NETWORK = 0xf80, NETWORK_MP = 0xd8, MP_MODE = 0x750;
constexpr uintptr_t ENTRANT_SIZE = 0x88, ENTRANT_FLAGS = 0x4b, ENTRANT_VEHICLE = 0x82;
constexpr size_t MAX_ENTRANTS = 512;

uintptr_t head_at = 0, next_at = 0;

struct Pass {
    uintptr_t mode = 0;
    int pass = 0;
};
Pass walk;

guards::LogFirst<8> reordered{"walks"};
guards::LogFirst<4> rooms{"room walks"};

bool forced()
{
    static const bool on = [] {
        char v[16] = {};
        return GetEnvironmentVariableA("SWOFTY_HUMANS_FIRST", v, sizeof v) && !std::strcmp(v, "force");
    }();
    return on;
}

bool entrants(uintptr_t mode, uintptr_t &begin, size_t &n)
{
    uintptr_t ev[2] = {};
    if (!swofty::mem::read(mode + MODE_ENTRANTS, ev) || !ev[0] || ev[1] < ev[0] || (ev[1] - ev[0]) % ENTRANT_SIZE ||
        (ev[1] - ev[0]) / ENTRANT_SIZE > MAX_ENTRANTS)
        return false;
    begin = ev[0];
    n = (ev[1] - ev[0]) / ENTRANT_SIZE;
    return true;
}

uint8_t mp_mode(uintptr_t mode)
{
    uintptr_t network = 0, mp = 0;
    uint8_t value = 0;
    if (!swofty::mem::read(mode + MODE_NETWORK, network) || !network || !swofty::mem::read(network + NETWORK_MP, mp) ||
        !mp || !swofty::mem::read(mp + MP_MODE, value))
        return 0;
    return value;
}

hf::Walk survey(uintptr_t mode, uintptr_t begin, size_t n, int32_t budget)
{
    hf::Walk w{.budget = budget, .mp_mode = mp_mode(mode), .force = forced()};
    for (size_t i = 0; i < n; i++) {
        uint8_t flags = 0;
        swofty::mem::read(begin + i * ENTRANT_SIZE + ENTRANT_FLAGS, flags);
        if (flags & hf::HUMAN) {
            w.humans++;
            w.human_after_ai = w.human_after_ai || w.ais;
        } else
            w.ais++;
    }
    return w;
}

void start(SwoftyContext *c)
{
    uintptr_t begin = 0;
    size_t n = 0;
    if (!entrants(c->rsi, begin, n) || c->r14 != begin)
        return;
    hf::Walk w = survey(c->rsi, begin, n, int32_t(uint32_t(c->r13)));
    hf::Order o = hf::order(w);
    if (o == hf::Order::room) {
        if (auto line = rooms.note())
            swofty::log("[cap] humans first: this session is a %s room, so its %zu cars keep the game's order and a "
                        "human may get a vehicle id past %zu%s",
                        w.mp_mode == 1 ? "LAN" : "crossplay", hf::cars(w), hf::STOCK_CARS - 1, line.tail);
        return;
    }
    if (o == hf::Order::humans_first)
        walk = {c->rsi, 1};
}

void entrant_head(SwoftyContext *c)
{
    if (!walk.pass)
        start(c);
    if (!walk.pass || c->rsi != walk.mode)
        return;
    uint8_t flags = 0;
    swofty::mem::read(c->r14 + ENTRANT_FLAGS, flags);
    if (hf::pass_of(flags) != walk.pass)
        c->rip = next_at;
}

void log_ids(uintptr_t mode)
{
    uintptr_t begin = 0;
    size_t n = 0;
    if (!entrants(mode, begin, n))
        return;
    char ids[256] = {};
    int k = 0;
    size_t humans = 0, ais = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t flags = 0, id = 0xff;
        swofty::mem::read(begin + i * ENTRANT_SIZE + ENTRANT_FLAGS, flags);
        swofty::mem::read(begin + i * ENTRANT_SIZE + ENTRANT_VEHICLE, id);
        if (id == 0xff)
            continue;
        if (!(flags & hf::HUMAN)) {
            ais++;
            continue;
        }
        humans++;
        if (k < int(sizeof ids) - 8)
            k += std::snprintf(ids + k, sizeof ids - size_t(k), "%s%u", humans > 1 ? "," : "", id);
    }
    if (auto line = reordered.note())
        swofty::log("[cap] humans first: %zu cars, the %zu human entrants took vehicle ids %s ahead of %zu AI%s", humans + ais,
                    humans, k ? ids : "-", ais, line.tail);
}

void entrants_done(SwoftyContext *c)
{
    if (!walk.pass || c->rsi != walk.mode)
        return;
    if (walk.pass == 1) {
        uintptr_t begin = 0;
        size_t n = 0;
        if (entrants(c->rsi, begin, n) && n) {
            walk.pass = 2;
            c->r14 = begin;
            c->rip = head_at;
            return;
        }
    }
    walk = {};
    log_ids(c->rsi);
}

guards::SiteGuard guard{guards::CoreSetId::humans_first,
                        {
                            .set = MIXIN,
                            .name = "[cap] humans first guard",
                            .env = "SWOFTY_HUMANS_FIRST",
                            .keeps = {{HEAD, &head_at}, {NEXT, &next_at}},
                            .needs = {HEAD, NEXT, DONE},
                            .mixins = {{HEAD, SWOFTY_MIXIN_SITE, 100, (void *)&entrant_head, nullptr},
                                       {DONE, SWOFTY_MIXIN_SITE, 100, (void *)&entrants_done, nullptr}},
                            .armed = "a session of more than 27 cars gives its human drivers the first vehicle ids "
                                     "instead of the last, outside LAN and crossplay rooms",
                        }};

}
