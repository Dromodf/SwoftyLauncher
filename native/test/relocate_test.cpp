// Host-native unit test for the core's relocation plans (native/src/core/capacity/relocate_logic.hpp).
// Built and run by native/test/run_tests.sh relocate.
//
// The decoded fields stand for real instructions of the KB build: the VehicleSystem allocation `mov edx, 0x290`
// (0x1407e82b4), the table store `mov [rsi+rcx*8+0xb0], rax` (0x142f45a0a), the pit lane bound `cmp dl, 0x1a`
// (0x1434bc56e) and a rip-relative read of the engine vehicle table.

#include "core/capacity/relocate_logic.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>

namespace cap = swofty_core::capacity;

static int failed = 0;

static void expect(bool ok, const char *what)
{
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        failed++;
}

constexpr cap::Move GROW_IN_PLACE[] = {
    {.from = 0x180, .to = 0x188, .size = 8},
    {.from = 0x188, .to = 0x290, .size = 0x108},
};
constexpr cap::Accessor NONE[] = {{"site_none", cap::Field::disp, 0}};

constexpr cap::Plan plan(const char *name, cap::Owner owner, std::span<const cap::Move> moves)
{
    return {name, "SWOFTY_TEST", owner, moves, NONE};
}

constexpr cap::Plan HEAP = plan("vehicle system", cap::Owner::heap("site_size", 0x290, 0xb0 + cap::VEHICLES * 8), GROW_IN_PLACE);

constexpr cap::Move TABLE[] = {{.from = 0, .to = 0x100, .size = cap::VEHICLES * 8}};
constexpr cap::Plan IMAGE = plan("vehicle table", cap::Owner::image("g_table", 0x100), TABLE);

static cap::Decoded disp32(int64_t disp)
{
    cap::Decoded d;
    d.length = 8;
    d.disp_size = 4;
    d.disp_offset = 4;
    d.disp = disp;
    d.operand_width = 64;
    return d;
}

static cap::Decoded imm(uint64_t value, uint8_t size, uint16_t width)
{
    cap::Decoded d;
    d.length = uint8_t(1 + size + 1);
    d.imm_size = size;
    d.imm_offset = 2;
    d.imm = value;
    d.operand_width = width;
    return d;
}

int main()
{
    cap::Layout l = cap::layout(HEAP);
    expect(l.ok, "the grow-in-place plan lays out");
    expect(l.offset[0] == 0x2b0 && l.offset[1] == 0x2b8, "moved fields start past the grown table, offsets kept mod 16");
    expect(l.size == 0x3c0, "the owner grows to 0x3c0 bytes");
    expect(cap::moved(HEAP, l, 0x180) == 0x2b0 && cap::moved(HEAP, l, 0x270) == 0x2b8 + 0xe8,
           "a moved byte keeps its place in its field");
    expect(cap::moved(HEAP, l, 0xb0 + 8 * 40) == 0xb0 + 8 * 40, "a byte outside every move stays");

    cap::Where w{0x1407e82b4, 0x140000000, 0, 0};
    cap::Patch p = cap::patch(HEAP, l, {"site_size", cap::Field::imm, 0x290}, imm(0x290, 4, 32), w);
    expect(p.ok && p.size == 4 && p.offset == 2 && p.bytes == 0x3c0, "the allocation size becomes the grown size");

    p = cap::patch(HEAP, l, {"site_count", cap::Field::disp, 0x180}, disp32(0x180), w);
    expect(p.ok && p.size == 4 && p.offset == 4 && p.bytes == 0x2b0, "the count's displacement follows its move");
    p = cap::patch(HEAP, l, {"site_cfg", cap::Field::disp, 0x1d0}, disp32(0x1d0), w);
    expect(p.ok && p.bytes == 0x2b8 + 0x48, "a config field's displacement follows its move");
    p = cap::patch(HEAP, l, {"site_end", cap::Field::disp, 0x180, 0xb0 + cap::VEHICLES * 8}, disp32(0x180), w);
    expect(p.ok && p.bytes == 0x2b0, "a table end pointer takes the value the plan gives");
    p = cap::patch(HEAP, l, {"site_table", cap::Field::disp, 0xb0}, disp32(0xb0), w);
    expect(!p.ok && std::strstr(p.error, "in no move"), "a displacement outside every move needs a value");
    p = cap::patch(HEAP, l, {"site_count", cap::Field::disp, 0x180}, disp32(0x188), w);
    expect(!p.ok && std::strstr(p.error, "the plan says"), "a displacement other than the plan's is refused");
    cap::Decoded small = disp32(0x68);
    small.disp_size = 1;
    p = cap::patch(HEAP, l, {"site_pit", cap::Field::disp, 0x68}, small, w);
    expect(!p.ok && std::strstr(p.error, "disp8"), "a disp8 instruction listed as disp is refused");
    p = cap::patch(HEAP, l, {"site_pit", cap::Field::disp8, 0x68}, small, w);
    expect(!p.ok && std::strstr(p.error, "hook"), "a disp8 accessor is refused until it has a hook");

    p = cap::patch(HEAP, l, {"site_bound", cap::Field::imm, 0x1a, cap::VEHICLES - 1}, imm(0x1a, 1, 8), w);
    expect(p.ok && p.size == 1 && p.bytes == 0x3f, "cmp dl, 0x1a becomes cmp dl, 0x3f");
    p = cap::patch(HEAP, l, {"site_bound", cap::Field::imm, 0x1a, 0xc0}, imm(0x1a, 1, 8), w);
    expect(p.ok && p.bytes == 0xc0, "an 8-bit operand takes an unsigned imm8");
    p = cap::patch(HEAP, l, {"site_bound", cap::Field::imm, 0x1a, 0xc0}, imm(0x1a, 1, 32), w);
    expect(!p.ok && std::strstr(p.error, "does not fit"), "a sign-extended imm8 cannot hold 0xc0");
    p = cap::patch(HEAP, l, {"site_bound", cap::Field::imm, 0x1b}, imm(0x1b, 1, 32), w);
    expect(!p.ok && std::strstr(p.error, "needs its new value"), "a bound without a new value is refused");
    p = cap::patch(HEAP, l, {"site_bound", cap::Field::imm, -1, 0x40}, imm(0xff, 1, 32), w);
    expect(p.ok && p.bytes == 0x40, "a sign-extended imm8 of -1 matches -1");
    p = cap::patch(HEAP, l, {"site_bound", cap::Field::imm, 0x1a, 0x3f}, imm(0x1b, 1, 8), w);
    expect(!p.ok, "an immediate other than the plan's is refused");

    cap::Layout il = cap::layout(IMAGE);
    expect(il.ok && il.offset[0] == 0 && il.size == cap::VEHICLES * 8, "an image owner's block holds the grown table");
    cap::Where iw{0x140602000, 0x140000000, 0x146ce86e0, 0x14d000000};
    cap::Decoded rip = disp32(0);
    rip.rip_relative = true;
    rip.length = 8;
    rip.disp = int64_t(0x146ce86e0 + 0x10) - int64_t(0x140602000 + 8);
    p = cap::patch(IMAGE, il, {"site_read", cap::Field::rip, 0x10}, rip, iw);
    expect(p.ok && int32_t(uint32_t(p.bytes)) == int64_t(0x14d000000 + 0x10) - int64_t(0x140602000 + 8),
           "a rip-relative read is retargeted into the block");
    p = cap::patch(IMAGE, il, {"site_read", cap::Field::rip, 0x18}, rip, iw);
    expect(!p.ok && std::strstr(p.error, "the plan says"), "a rip-relative read of another slot is refused");
    cap::Decoded based = disp32(0x6ce86e0 + 0x20);
    p = cap::patch(IMAGE, il, {"site_based", cap::Field::disp, 0x6ce86e0 + 0x20}, based, iw);
    expect(p.ok && p.bytes == 0xd000000 + 0x20, "an image-base-relative displacement is retargeted into the block");
    cap::Where far{0x140602000, 0x140000000, 0x146ce86e0, 0x1d0000000};
    p = cap::patch(IMAGE, il, {"site_read", cap::Field::rip, 0x10}, rip, far);
    expect(!p.ok && std::strstr(p.error, "reach"), "a block out of reach is refused");
    p = cap::patch(HEAP, l, {"site_read", cap::Field::rip, 0x10}, rip, w);
    expect(!p.ok, "a rip-relative accessor of a heap owner is refused");

    constexpr cap::Move OVERLAP[] = {{.from = 0x10, .to = 0x20, .size = 0x10}, {.from = 0x18, .to = 0x28, .size = 0x10}};
    constexpr cap::Owner SMALL_OWNER = cap::Owner::heap("s", 0x40);
    const cap::Plan BAD = plan("bad", SMALL_OWNER, OVERLAP);
    expect(!cap::layout(BAD).ok, "overlapping moves are refused");
    constexpr cap::Move SHRINK[] = {{.from = 0x10, .to = 0x20, .size = 8}};
    const cap::Plan SMALL = plan("small", SMALL_OWNER, SHRINK);
    expect(!cap::layout(SMALL).ok, "a move that shrinks is refused");
    constexpr cap::Move OUTSIDE[] = {{.from = 0x30, .to = 0x50, .size = 0x20}};
    const cap::Plan PAST = plan("past", SMALL_OWNER, OUTSIDE);
    expect(!cap::layout(PAST).ok, "a move past the owner is refused");

    if (failed) {
        std::printf("%d failed\n", failed);
        return 1;
    }
    std::printf("all passed\n");
    return 0;
}
