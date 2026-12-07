#pragma once

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <swofty_api.h>

// Car-vs-world contacts and deferred impulses (SwoftyContactOps). The game hands every contact that has a car body or
// wheel on one side to Car_Contact_ModifyVehicle before its solver runs; the core reads the record at that function's
// exit (site_Car_ContactModify_Exit, physics job threads) and hands it to each subscriber. An impulse an addon adds is
// queued and applied with Ne_PhysBody_ApplyImpulse after Ne_PhysUpdateStage_FinishStepNotifyBodies, once the world's
// step is done, so no body is written while a step integrates it. Everything here runs on physics threads: fixed
// arrays, atomics, no locks, no allocations.

namespace swofty_core::hooks::car_contacts {

constexpr uintptr_t CONTACT_FLAGS = 0x32, CONTACT_OBJECT_A = 0x38, CONTACT_OBJECT_B = 0x40, CONTACT_TAG_A = 0x48,
                    CONTACT_TAG_B = 0x50, CONTACT_POINT = 0x70, CONTACT_NORMAL = 0x80;
// body+0x378 is a pointer to the world centre of mass (body+0x180 on every body Ne_PhysWorld_CreateRigidBody makes),
// not the vector itself.
constexpr uintptr_t BODY_CENTRE = 0x180, BODY_ANGULAR = 0x210, BODY_LINEAR = 0x220, BODY_CENTRE_PTR = 0x378;
constexpr uintptr_t CAR_VEHICLE_ID = 0xe8, CAR_CHASSIS = 0x558, CHASSIS_BODY_HANDLE = 0x340, HANDLE_BODY = 0x18;

constexpr uint32_t MAX_SINKS = 8, MAX_HOPS = 6, QUEUE_SLOTS = 512;
constexpr float MAX_IMPULSE = 2.0e5f, MAX_ARM = 10.0f;

constexpr uint32_t material(const char (&code)[5])
{
    return uint32_t(uint8_t(code[0])) | uint32_t(uint8_t(code[1])) << 8 | uint32_t(uint8_t(code[2])) << 16 |
           uint32_t(uint8_t(code[3])) << 24;
}

constexpr uint32_t CAR_BODY = material("CARB"), CAR_WHEEL = material("CARW");

constexpr bool is_car(uint32_t tag) { return tag == CAR_BODY || tag == CAR_WHEEL; }

// A pointer chain from a collider object: each hop reads the pointer at base + offset.
struct Chain {
    uintptr_t hops[MAX_HOPS] = {};
    uint32_t count = 0;
};

// Where a collider leads: its rigid body (null for static track geometry) and, for a car's own collider, its CarLive.
struct Layout {
    Chain body, car;
};

template <class Read> uintptr_t follow(uintptr_t base, const Chain &c, Read &&read)
{
    if (!c.count)
        return 0;
    for (uint32_t i = 0; i < c.count && base; i++) {
        uintptr_t next = 0;
        if (!read(base + c.hops[i], &next, sizeof next))
            return 0;
        base = next;
    }
    return base;
}

struct Vec {
    float x = 0, y = 0, z = 0;
};

inline Vec sub(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline bool finite(Vec v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline float length(Vec v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

template <class Read> bool read_vec(uintptr_t at, Read &&read, Vec &out)
{
    float f[3];
    if (!read(at, f, sizeof f))
        return false;
    out = {f[0], f[1], f[2]};
    return finite(out);
}

template <class Read> bool centre_of(uintptr_t body, Read &&read, Vec &out)
{
    uintptr_t at = 0;
    return body && read(body + BODY_CENTRE_PTR, &at, sizeof at) && at && read_vec(at, read, out);
}

// The velocity of a body's material point at p: v + w x (p - centre of mass). A body that does not read moves not.
template <class Read> Vec velocity_at(uintptr_t body, Vec p, Read &&read)
{
    Vec v, w, c;
    if (!body || !read_vec(body + BODY_LINEAR, read, v) || !read_vec(body + BODY_ANGULAR, read, w) || !centre_of(body, read, c))
        return {};
    Vec r = cross(w, sub(p, c));
    return {v.x + r.x, v.y + r.y, v.z + r.z};
}

// The record at site_Car_ContactModify_Exit. rsi holds it on every path that ran the modifier, which also stores it
// in the one-slot cache. The early out (record == slot) jumps straight to the exit with rsi still the caller's world
// object and rcx the record. Nothing clears the slot and records are reused every step, so for a car-vs-world record
// the early out only means a stale slot (only car materials carry this callback, so a world contact is seen once):
// that record is taken from rcx. A car-vs-car record seen twice is refused by decode either way.
inline uintptr_t exit_record(uintptr_t rsi, uintptr_t rcx, uintptr_t slot)
{
    if (!slot)
        return 0;
    if (rsi == slot)
        return rsi;
    return rcx == slot ? rcx : 0;
}

// Reads one contact record into a world contact: one side a car body or wheel, the other anything else. A car-vs-car
// record, one the game drops (flags bit 0, not solved) or one whose fields do not read gives false.
template <class Read> bool decode(uintptr_t record, const Layout &layout, Read &&read, SwoftyWorldContact &out)
{
    uintptr_t tag_ptr[2] = {}, object[2] = {};
    uint32_t tag[2] = {};
    uint8_t flags = 0;
    if (!record || !read(record + CONTACT_FLAGS, &flags, 1) || (flags & 1))
        return false;
    if (!read(record + CONTACT_TAG_A, &tag_ptr[0], 8) || !read(record + CONTACT_TAG_B, &tag_ptr[1], 8) || !tag_ptr[0] ||
        !tag_ptr[1] || !read(tag_ptr[0], &tag[0], 4) || !read(tag_ptr[1], &tag[1], 4))
        return false;
    if (is_car(tag[0]) == is_car(tag[1]))
        return false;
    int car = is_car(tag[0]) ? 0 : 1, other = 1 - car;
    if (!read(record + CONTACT_OBJECT_A, &object[0], 8) || !read(record + CONTACT_OBJECT_B, &object[1], 8))
        return false;
    uintptr_t live = follow(object[car], layout.car, read);
    uint8_t id = 0xff;
    if (!live || !read(live + CAR_VEHICLE_ID, &id, 1))
        return false;
    Vec p, n;
    if (!read_vec(record + CONTACT_POINT, read, p) || !read_vec(record + CONTACT_NORMAL, read, n))
        return false;
    Vec mine = velocity_at(follow(object[car], layout.body, read), p, read);
    Vec theirs = velocity_at(follow(object[other], layout.body, read), p, read);
    Vec rel = sub(mine, theirs);
    out = {};
    out.size = sizeof out;
    out.car = id;
    out.handle = reinterpret_cast<void *>(live);
    out.material = tag[other];
    out.part = tag[car];
    out.point[0] = p.x, out.point[1] = p.y, out.point[2] = p.z;
    out.normal[0] = n.x, out.normal[1] = n.y, out.normal[2] = n.z;
    out.velocity[0] = rel.x, out.velocity[1] = rel.y, out.velocity[2] = rel.z;
    return true;
}

// The subscribers. A slot's context is stored before its function and the function cleared first, so a physics thread
// that loads a function always sees its context.
class Sinks {
public:
    int add(SwoftyWorldContactFn fn, void *ctx, uint32_t *token)
    {
        if (!fn)
            return SWOFTY_ASSET_INVALID;
        for (uint32_t i = 0; i < MAX_SINKS; i++) {
            Slot &s = slots_[i];
            if (s.used.exchange(true, std::memory_order_acq_rel))
                continue;
            s.ctx.store(ctx, std::memory_order_relaxed);
            s.fn.store(fn, std::memory_order_release);
            uint32_t gen = ++s.gen;
            live_.fetch_add(1, std::memory_order_relaxed);
            if (token)
                *token = (gen << 8) | (i + 1);
            return SWOFTY_ASSET_OK;
        }
        return SWOFTY_REFUSED;
    }

    int remove(uint32_t token)
    {
        uint32_t i = (token & 0xff) - 1;
        if (!token || i >= MAX_SINKS || slots_[i].gen != token >> 8 || !slots_[i].used.load(std::memory_order_acquire))
            return SWOFTY_ASSET_INVALID;
        Slot &s = slots_[i];
        s.fn.store(nullptr, std::memory_order_release);
        s.ctx.store(nullptr, std::memory_order_relaxed);
        live_.fetch_sub(1, std::memory_order_relaxed);
        s.used.store(false, std::memory_order_release);
        return SWOFTY_ASSET_OK;
    }

    bool any() const { return live_.load(std::memory_order_relaxed) != 0; }

    void fire(const SwoftyWorldContact &c) const
    {
        for (const Slot &s : slots_)
            if (auto fn = s.fn.load(std::memory_order_acquire))
                fn(s.ctx.load(std::memory_order_relaxed), &c);
    }

private:
    struct Slot {
        std::atomic<SwoftyWorldContactFn> fn{nullptr};
        std::atomic<void *> ctx{nullptr};
        std::atomic<bool> used{false};
        uint32_t gen = 0;
    };
    Slot slots_[MAX_SINKS];
    std::atomic<uint32_t> live_{0};
};

struct alignas(16) Impulse {
    float j[4] = {};
    float p[4] = {};
    void *handle = nullptr;
    uint32_t car = 0;
};

// An impulse is applied only when it and its point are finite, it is at most MAX_IMPULSE N s and its point is within
// MAX_ARM m of the body's centre (checked at the drain, where the body is known).
inline bool sane(const float *j, const float *p)
{
    Vec J{j[0], j[1], j[2]}, P{p[0], p[1], p[2]};
    return finite(J) && finite(P) && length(J) <= MAX_IMPULSE;
}

// Bounded multi-producer queue (contact handlers on any physics thread, the flow thread) with one consumer at a time
// (the safe point). A full queue drops the impulse and counts it. A slot's sequence is stored less its index, so a
// zeroed queue is a ready one and the core's queue needs no constructor.
template <uint32_t N> class ImpulseQueue {
    static_assert(N && (N & (N - 1)) == 0, "a power of two");

public:
    constexpr ImpulseQueue() = default;

    bool push(const Impulse &v)
    {
        uint32_t pos = tail_.load(std::memory_order_relaxed);
        for (;;) {
            uint32_t i = pos & (N - 1);
            Slot &s = slots_[i];
            int32_t d = int32_t(s.seq.load(std::memory_order_acquire) + i - pos);
            if (d == 0) {
                if (tail_.compare_exchange_weak(pos, pos + 1, std::memory_order_relaxed)) {
                    s.value = v;
                    s.seq.store(pos + 1 - i, std::memory_order_release);
                    return true;
                }
            } else if (d < 0) {
                dropped_.fetch_add(1, std::memory_order_relaxed);
                return false;
            } else
                pos = tail_.load(std::memory_order_relaxed);
        }
    }

    template <class F> uint32_t drain(F &&apply)
    {
        if (draining_.exchange(true, std::memory_order_acquire))
            return 0;
        uint32_t n = 0;
        for (;;) {
            uint32_t i = head_ & (N - 1);
            Slot &s = slots_[i];
            if (int32_t(s.seq.load(std::memory_order_acquire) + i - (head_ + 1)) < 0)
                break;
            Impulse v = s.value;
            s.seq.store(head_ + N - i, std::memory_order_release);
            head_++;
            apply(v);
            n++;
        }
        draining_.store(false, std::memory_order_release);
        return n;
    }

    uint32_t dropped() const { return dropped_.load(std::memory_order_relaxed); }

private:
    struct Slot {
        std::atomic<uint32_t> seq{0};
        Impulse value;
    };
    Slot slots_[N];
    std::atomic<uint32_t> tail_{0};
    std::atomic<bool> draining_{false};
    uint32_t head_ = 0;
    std::atomic<uint32_t> dropped_{0};
};

// The rigid body of a car: [[CarLive +0x558] +0x340] +0x18, the chassis' body handle and the handle's body.
template <class Read> uintptr_t car_body(uintptr_t live, Read &&read)
{
    Chain c;
    c.hops[0] = CAR_CHASSIS, c.hops[1] = CHASSIS_BODY_HANDLE, c.hops[2] = HANDLE_BODY;
    c.count = 3;
    return follow(live, c, read);
}

// Applies one queued impulse when its car still holds that slot: the vehicle table's entry for the car is the handle
// the impulse was queued for, and the point is within reach of the body. Answers whether it applied.
template <class Read, class Slot, class Apply> bool apply(const Impulse &v, Read &&read, Slot &&slot, Apply &&apply_impulse)
{
    uintptr_t live = slot(v.car);
    if (!live || reinterpret_cast<void *>(live) != v.handle)
        return false;
    uintptr_t body = car_body(live, read);
    Vec c;
    if (!body || !centre_of(body, read, c) || length(sub({v.p[0], v.p[1], v.p[2]}, c)) > MAX_ARM)
        return false;
    apply_impulse(reinterpret_cast<void *>(body), v.j, v.p);
    return true;
}

}
