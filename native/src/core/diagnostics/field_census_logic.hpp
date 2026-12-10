#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace runtime::field_census {

constexpr size_t MAX_WATCHES = 8;
constexpr size_t NAME_SIZE = 16;
constexpr uint32_t MAX_SPAN = 0x10000;
constexpr size_t SLOTS = 4096;
constexpr uint64_t RIP_LIMIT = uint64_t(1) << 40;
constexpr uint8_t KIND_READ = 1;
constexpr uint8_t KIND_WRITE = 2;
constexpr uint8_t KIND_EXECUTE = 4;

struct Watch {
    char name[NAME_SIZE] = {};
    uint64_t at = 0;
    bool deref = false;
    uint32_t lo = 0;
    uint32_t hi = 0;
};

struct Spec {
    Watch watches[MAX_WATCHES];
    size_t count = 0;
};

inline bool number(const char *&p, uint64_t &out)
{
    char *end = nullptr;
    unsigned long long v = std::strtoull(p, &end, 0);
    if (end == p)
        return false;
    out = v;
    p = end;
    return true;
}

inline bool parse(const char *text, Spec &out, char *error, size_t n)
{
    out = Spec{};
    const char *p = text ? text : "";
    while (*p) {
        if (out.count == MAX_WATCHES) {
            std::snprintf(error, n, "more than %zu watches", MAX_WATCHES);
            return false;
        }
        Watch w;
        size_t len = 0;
        while (*p && *p != ':' && *p != ',') {
            if (len + 1 < NAME_SIZE)
                w.name[len++] = *p;
            p++;
        }
        if (!len || *p != ':') {
            std::snprintf(error, n, "watch %zu: expected name:[*]address:lo:hi", out.count + 1);
            return false;
        }
        p++;
        if (*p == '*') {
            w.deref = true;
            p++;
        }
        uint64_t at = 0, lo = 0, hi = 0;
        if (!number(p, at) || *p++ != ':' || !number(p, lo) || *p++ != ':' || !number(p, hi)) {
            std::snprintf(error, n, "watch %s: expected name:[*]address:lo:hi", w.name);
            return false;
        }
        if (!at || hi <= lo || hi - lo > MAX_SPAN || hi > MAX_SPAN) {
            std::snprintf(error, n, "watch %s: needs an address and 0 <= lo < hi <= 0x%x", w.name, MAX_SPAN);
            return false;
        }
        w.at = at;
        w.lo = uint32_t(lo);
        w.hi = uint32_t(hi);
        out.watches[out.count++] = w;
        if (*p == ',')
            p++;
        else if (*p) {
            std::snprintf(error, n, "watch %s: unexpected '%c'", w.name, *p);
            return false;
        }
    }
    if (!out.count) {
        std::snprintf(error, n, "no watch");
        return false;
    }
    return true;
}

inline uint64_t pack(uint64_t rip, uint32_t offset, uint32_t watch)
{
    return (rip & (RIP_LIMIT - 1)) | (uint64_t(offset & 0xffff) << 40) | (uint64_t(watch & 0xff) << 56);
}

inline uint64_t key_rip(uint64_t key) { return key & (RIP_LIMIT - 1); }
inline uint32_t key_offset(uint64_t key) { return uint32_t((key >> 40) & 0xffff); }
inline uint32_t key_watch(uint64_t key) { return uint32_t(key >> 56); }

struct Hit {
    bool hit = false;
    uint32_t watch = 0;
    uint32_t offset = 0;
};

inline Hit match(const std::atomic<uint64_t> *bases, const Spec &spec, uint64_t address)
{
    for (size_t i = 0; i < spec.count; i++) {
        uint64_t b = bases[i].load(std::memory_order_relaxed);
        if (!b)
            continue;
        const Watch &w = spec.watches[i];
        if (address >= b + w.lo && address < b + w.hi)
            return {true, uint32_t(i), uint32_t(address - b)};
    }
    return {};
}

class Table {
public:
    bool note(uint64_t key, uint8_t kind)
    {
        if (!key)
            return false;
        size_t i = size_t((key * 0x9e3779b97f4a7c15ull) >> 52) & (SLOTS - 1);
        for (size_t probe = 0; probe < SLOTS; probe++, i = (i + 1) & (SLOTS - 1)) {
            uint64_t k = keys_[i].load(std::memory_order_acquire);
            if (!k) {
                uint64_t expected = 0;
                if (keys_[i].compare_exchange_strong(expected, key, std::memory_order_acq_rel))
                    k = key;
                else
                    k = expected;
            }
            if (k != key)
                continue;
            hits_[i].fetch_add(1, std::memory_order_relaxed);
            kinds_[i].fetch_or(kind, std::memory_order_relaxed);
            return true;
        }
        dropped_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

    template <class F> void each_new(F &&f)
    {
        for (size_t i = 0; i < SLOTS; i++) {
            uint64_t k = keys_[i].load(std::memory_order_acquire);
            if (!k || logged_[i].load(std::memory_order_relaxed))
                continue;
            logged_[i].store(true, std::memory_order_relaxed);
            f(k, kinds_[i].load(std::memory_order_relaxed), hits_[i].load(std::memory_order_relaxed));
        }
    }

    size_t size() const
    {
        size_t n = 0;
        for (size_t i = 0; i < SLOTS; i++)
            n += keys_[i].load(std::memory_order_relaxed) != 0;
        return n;
    }

    uint64_t dropped() const { return dropped_.load(std::memory_order_relaxed); }

private:
    std::atomic<uint64_t> keys_[SLOTS] = {};
    std::atomic<uint32_t> hits_[SLOTS] = {};
    std::atomic<uint8_t> kinds_[SLOTS] = {};
    std::atomic<bool> logged_[SLOTS] = {};
    std::atomic<uint64_t> dropped_{0};
};

inline const char *kind_text(uint8_t kind)
{
    switch (kind & (KIND_READ | KIND_WRITE | KIND_EXECUTE)) {
    case KIND_READ:
        return "read";
    case KIND_WRITE:
        return "write";
    case KIND_READ | KIND_WRITE:
        return "read+write";
    default:
        return "execute";
    }
}

inline uint8_t kind_of(uint64_t access)
{
    return access == 1 ? KIND_WRITE : access == 8 ? KIND_EXECUTE : KIND_READ;
}

}
