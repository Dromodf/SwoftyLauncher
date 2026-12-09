#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include <swofty/json.hpp>

// Online careers: careers of an online career mode (facts::mode_of: career_<n>_online), and the career of a room. Both
// games of a room key the room's career by the id the room gives it (its shared id), <data group>.online:<shared id>,
// not by the local save slot, which differs per game and changes at the first save. A room's game holds career.loaded
// until it is in the room's career: the game names the career (online_career_slot, the session plugin), or it reaches
// Team HQ. A new career that reaches Team HQ before the game names it runs under a provisional online id, re-keyed to
// the shared id when the game names it. An online career outside a room keeps its save slot id. online_career.cpp
// feeds the gate; this header has no game calls.

namespace career::online {

enum class Role : uint8_t { none, host, joiner };

inline const char *role_name(Role r) { return r == Role::host ? "host" : r == Role::joiner ? "joiner" : "none"; }

struct Boot {
    bool room = false, career = false;
    Role role = Role::none;
    std::string shared, code;
};

inline bool shared_id_ok(std::string_view id)
{
    if (id.empty() || id.size() > 64)
        return false;
    for (unsigned char c : id)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-'))
            return false;
    return true;
}

// The direct start request (SWOFTY_DIRECT_START, or swofty\direct_start.json): {"target": "room", "role": "host" or
// "join", "mode": "career", "career_id", "room"}. A bare target in the variable names no role.
inline Boot boot_of(const std::string &env, const std::string &file_text)
{
    Boot b;
    if (!env.empty() && env[0] != '@') {
        b.room = env == "room";
        return b;
    }
    if (file_text.empty())
        return b;
    swofty::json::Error e;
    swofty::json::Value v = swofty::json::parse(file_text, &e);
    if (!e.ok() || !v.is_object() || v["target"].as_string() != "room")
        return b;
    b.room = true;
    b.career = v["mode"].as_string() == "career";
    std::string_view role = v["role"].as_string();
    b.role = role == "host" ? Role::host : role == "join" ? Role::joiner : Role::none;
    const swofty::json::Value &id = v["career_id"];
    std::string shared = id.is_int() ? std::to_string(id.as_int()) : std::string(id.as_string());
    if (b.career && shared_id_ok(shared))
        b.shared = shared;
    std::string_view code = v["room"].as_string();
    if (code.size() <= 32)
        b.code = std::string(code);
    return b;
}

inline std::string career_id(std::string_view data_group, std::string_view shared)
{
    return (data_group.empty() ? std::string() : std::string(data_group) + ".") + "online:" + std::string(shared);
}

inline bool is_online_id(std::string_view id)
{
    size_t cut = id.rfind(':');
    if (cut == std::string_view::npos)
        return false;
    std::string_view mode = id.substr(0, cut);
    constexpr std::string_view online = "online", dotted = ".online";
    return mode == online || (mode.size() > dotted.size() && mode.substr(mode.size() - dotted.size()) == dotted);
}

// A joiner never writes an online career's addon data: the host's copy replaces it at each load. The restore before
// career.loaded writes it on either role.
inline bool may_write(Role role, bool online_id, bool restoring) { return !online_id || role != Role::joiner || restoring; }

// What the gate decided for a career.loaded edge. online: an online career; room: the room's career, keyed by shared
// (empty: a new career the game has not named yet, which runs under a provisional online id until it does); held: the
// edge waits; created: the career is new to this game.
struct Load {
    bool online = false, room = false, held = false, created = false;
    std::string shared, why;
};

enum class Named { accepted, same, refused, invalid };

class Gate {
public:
    void boot(const Boot &b)
    {
        boot_ = b;
        role_ = b.role;
        expected_ = b.shared;
        created_ = b.career && b.shared.empty();
    }

    const Boot &booted() const { return boot_; }
    Role role() const { return role_; }
    const std::string &room_career() const { return expected_; }
    bool held() const { return held_; }
    bool due() const { return held_ && due_; }
    bool online_now() const { return loaded_online_ && !held_; }

    // A career.loaded edge. label_known: the game mode's label was read; online_label: it is an online career mode.
    Load load(bool online_label, bool label_known)
    {
        Load l;
        l.online = online_label || (!label_known && boot_.career);
        loaded_online_ = l.online;
        keyed_ = false;
        if (!l.online || !boot_.career)
            return l;
        if (named_.empty()) {
            held_ = true;
            due_ = false;
            l.online = l.room = l.held = true;
            l.why = expected_.empty() ? "a new career: it loads at Team HQ, or once the game names it"
                                      : "the game has not confirmed it loaded the room's career " + expected_;
            return l;
        }
        return release();
    }

    Named name(const std::string &shared, Role role, std::string &why)
    {
        if (!shared_id_ok(shared)) {
            why = "'" + shared + "' is not a shared career id";
            return Named::invalid;
        }
        if (role != Role::none)
            role_ = role;
        if (!expected_.empty() && shared != expected_) {
            why = "this room's career is " + expected_;
            return Named::refused;
        }
        if (shared == named_)
            return Named::same;
        expected_ = named_ = shared;
        if (held_)
            due_ = true;
        else if (loaded_online_ && boot_.career && !keyed_)
            rekey_ = keyed_ = true;
        return Named::accepted;
    }

    // Team HQ entered while the load is held: the game is in the room's career once it shows its Team HQ.
    Load hub()
    {
        if (!held_)
            return {};
        named_ = expected_;
        return release();
    }

    Load take()
    {
        if (!due()) {
            Load l;
            l.online = l.room = l.held = held_;
            return l;
        }
        return release();
    }

    // The shared id a career loaded under a provisional id was named since (a re-key to do), else empty.
    std::string take_rekey()
    {
        std::string to = rekey_ ? named_ : std::string();
        rekey_ = false;
        return to;
    }

    // A career.unloaded edge: true when its load was held, so nothing announced it.
    bool unloaded()
    {
        bool was = held_;
        held_ = due_ = loaded_online_ = keyed_ = rekey_ = false;
        named_.clear();
        return was;
    }

private:
    Load release()
    {
        Load l;
        l.online = l.room = true;
        l.shared = named_;
        l.created = created_;
        created_ = held_ = due_ = false;
        loaded_online_ = true;
        keyed_ = !named_.empty();
        return l;
    }

    Boot boot_;
    Role role_ = Role::none;
    std::string expected_, named_;
    bool held_ = false, due_ = false, created_ = false, loaded_online_ = false, keyed_ = false, rekey_ = false;
};

// What a career.loaded runs, in order: an online career's shared data is restored before the appliers activate and
// before any handler hears career.loaded.
struct LoadSteps {
    std::function<void()> restore, activate, announce;
};

inline void run_load(const Load &l, const LoadSteps &s)
{
    if (!l.shared.empty() && s.restore)
        s.restore();
    if (s.activate)
        s.activate();
    if (s.announce)
        s.announce();
}

}
