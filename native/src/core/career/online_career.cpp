#include "core/runtime/runtime.hpp"

#include <windows.h>

#include <swofty/mixin.hpp>

#include <mutex>
#include <set>
#include <string>

#include "core/apply/facts.hpp"
#include "core/apply/moments.hpp"
#include "core/career/online_career_logic.hpp"
#include "core/hooks/hooks.hpp"

// Online careers in game (online_career_logic.hpp): the room from the direct start request, the gate that keys and
// holds the room's career, the room facts, the restore before the career's career.loaded and the joiner's write rule.

namespace {

namespace co = career::online;
namespace hk = swofty_core::hooks;

struct State {
    std::mutex mu;
    std::once_flag booted;
    co::Gate gate;
    DWORD restoring = 0;
    std::set<std::string> refused;
};

State &state()
{
    static State s;
    return s;
}

co::Boot read_boot()
{
    char env[1024] = {};
    DWORD n = GetEnvironmentVariableA("SWOFTY_DIRECT_START", env, sizeof env);
    std::string value = n && n < sizeof env ? env : "", text;
    if (!value.empty() && value[0] == '@')
        text = runtime::read_file(runtime::wide(value.substr(1)), size_t(1) << 16);
    else if (value.empty())
        text = runtime::read_file(runtime::swofty_root() + L"direct_start.json", size_t(1) << 16);
    return co::boot_of(value, text);
}

void publish_room()
{
    State &s = state();
    co::Boot b;
    std::string role, career;
    {
        std::lock_guard g(s.mu);
        b = s.gate.booted();
        role = co::role_name(s.gate.role());
        career = s.gate.room_career();
    }
    if (!b.room)
        return;
    hk::update_facts([&](hk::Facts &f) {
        if (!f.room)
            f.room.emplace();
        f.room->role = role;
        f.room->career = career;
        f.room->code = b.code;
    });
}

void ensure_boot()
{
    State &s = state();
    std::call_once(s.booted, [&] {
        co::Boot b = read_boot();
        {
            std::lock_guard g(s.mu);
            s.gate.boot(b);
        }
        if (!b.room)
            return;
        swofty::log("[career] room start: role %s, %s", co::role_name(b.role),
                    !b.career          ? "not a career room"
                    : b.shared.empty() ? "a career room with no career yet"
                                       : ("a career room for career " + b.shared).c_str());
        publish_room();
    });
}

}

namespace runtime {

void online_career_setup() { ensure_boot(); }

bool online_career_name(const std::string &shared, int role, const char *source, std::string &why)
{
    ensure_boot();
    State &s = state();
    co::Role r = role == 1 ? co::Role::host : role == 2 ? co::Role::joiner : co::Role::none;
    co::Named n;
    bool due;
    std::string rekey;
    {
        std::lock_guard g(s.mu);
        n = s.gate.name(shared, r, why);
        due = s.gate.due();
        rekey = s.gate.take_rekey();
    }
    if (n == co::Named::same)
        return true;
    if (n != co::Named::accepted) {
        swofty::log("[career] online career: %s names career '%s', refused: %s", source, shared.c_str(), why.c_str());
        return false;
    }
    swofty::log("[career] online career: %s names the room's career %s%s", source, shared.c_str(),
                due ? "; its held career.loaded follows" : "");
    if (!rekey.empty())
        snapshots_career_rekey(rekey);
    publish_room();
    return true;
}

void online_career_slot(uint64_t career_id)
{
    std::string why;
    online_career_name(std::to_string(career_id), 0, "the game's save slot", why);
}

career::online::Load online_career_load()
{
    ensure_boot();
    std::string label = swofty_core::apply::moments::current_mode_label();
    bool online = swofty_core::apply::facts::mode_of(label) == "online_career";
    State &s = state();
    co::Load l;
    {
        std::lock_guard g(s.mu);
        l = s.gate.load(online, !label.empty());
    }
    if (l.held)
        swofty::log("[career] career.loaded held (game mode %s): %s", label.empty() ? "unread" : label.c_str(), l.why.c_str());
    return l;
}

career::online::Load online_career_hub()
{
    State &s = state();
    co::Load l;
    {
        std::lock_guard g(s.mu);
        l = s.gate.hub();
    }
    if (l.room)
        swofty::log("[career] Team HQ shows the room's career%s; its held career.loaded follows",
                    l.shared.empty() ? " (a new one the game has not named yet)" : (" " + l.shared).c_str());
    return l;
}

career::online::Load online_career_take()
{
    State &s = state();
    std::lock_guard g(s.mu);
    return s.gate.take();
}

bool online_career_held()
{
    State &s = state();
    std::lock_guard g(s.mu);
    return s.gate.held();
}

bool online_career_unloaded()
{
    State &s = state();
    std::lock_guard g(s.mu);
    return s.gate.unloaded();
}

bool online_career_now()
{
    State &s = state();
    std::lock_guard g(s.mu);
    return s.gate.online_now();
}

void online_career_restore(const std::string &career, const std::string &shared)
{
    State &s = state();
    career_saves_known(career);
    {
        std::lock_guard g(s.mu);
        s.restoring = GetCurrentThreadId();
    }
    bool ran = session_host_career_restore(career.c_str(), shared.c_str());
    {
        std::lock_guard g(s.mu);
        s.restoring = 0;
    }
    swofty::log("[career] online career %s: %s before career.loaded", career.c_str(),
                ran ? "the session plugin restored its addon data" : "no restore listener");
}

bool online_career_may_write(const std::string &career, const char *addon)
{
    ensure_boot();
    State &s = state();
    std::string who = addon ? addon : "";
    std::lock_guard g(s.mu);
    if (co::may_write(s.gate.role(), co::is_online_id(career), s.restoring == GetCurrentThreadId()))
        return true;
    if (s.refused.insert(who).second)
        swofty::log("[saves] %s: data for online career %s is refused on the joiner; the host's copy is restored at each load",
                    who.c_str(), career.c_str());
    return false;
}

}
