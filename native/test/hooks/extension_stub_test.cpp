// Host test for the extension table stubs (native/src/core/capacity/extension_stub_logic.hpp): each stub is built from
// a real site's bytes and decoded back, instruction by instruction. Built and run by native/test/run_tests.sh
// extension_stub.
//
// Sites (KB build): `imul r14, rbx, 0x70` in Car_TerminalDamage_UpdateVehicle (0x142f164b7), the writer's
// `imul rcx, [rsi+0xc20], 0x70` (0x142f15e1c), a VehicleHelperSystem cache read `mov rax, [rcx+rdx*8+0xa0]` and a record
// walk's `add rbx, 0x70`.

#include "core/capacity/extension_stub_logic.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace cap = swofty_core::capacity;
namespace stub = swofty_core::capacity::extstub;

static int failed = 0;

static void expect(bool ok, const char *what)
{
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        failed++;
}

constexpr cap::Extension RECORDS{.name = "records", .base = 0x50, .stride = 0x70, .cap = 27, .count = 0xc20};
constexpr cap::Extension CACHE{.name = "cache", .base = 0xa0, .stride = 8, .cap = 27};
constexpr int64_t RECORDS_GAP = 0x390, CACHE_GAP = 0x650;

// The stub's instructions as text, up to its absolute jump back (whose 8-byte address is not code).
static std::vector<std::string> listing(const stub::Stub &s)
{
    std::vector<std::string> out;
    if (!s.ok)
        return {std::string("<refused: ") + s.error + ">"};
    ZydisDecoder z;
    ZydisDecoderInit(&z, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
    ZydisFormatter f;
    ZydisFormatterInit(&f, ZYDIS_FORMATTER_STYLE_INTEL);
    for (size_t at = 0; at < size_t(s.back) - 6;) {
        ZydisDecodedInstruction i;
        ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
        if (!ZYAN_SUCCESS(ZydisDecoderDecodeFull(&z, s.bytes + at, s.back - at, &i, ops)))
            return {"<bad>"};
        char text[96];
        ZydisFormatterFormatInstruction(&f, &i, ops, i.operand_count_visible, text, sizeof text, at, nullptr);
        out.push_back(text);
        at += i.length;
    }
    return out;
}

static bool same(const std::vector<std::string> &got, const std::vector<std::string> &want)
{
    if (got == want)
        return true;
    for (const std::string &g : got)
        std::printf("      | %s\n", g.c_str());
    return false;
}

static bool ends_with_jump_back(const stub::Stub &s)
{
    static const uint8_t jump[6] = {0xff, 0x25, 0, 0, 0, 0};
    return s.back >= 6 && s.length == s.back + 8 && std::memcmp(s.bytes + s.back - 6, jump, 6) == 0;
}

static void index_stubs()
{
    const uint8_t imul[] = {0x4c, 0x6b, 0xf3, 0x70, 0x4a, 0x8d, 0x3c, 0x31};
    stub::Stub s = stub::index(imul, sizeof imul, RECORDS, RECORDS_GAP);
    expect(s.ok && s.original == 4 && ends_with_jump_back(s), "the update's imul gets a stub that jumps back");
    expect(same(listing(s),
                {"imul r14, rbx, 0x70", "pushfq", "cmp r14, 0xBD0", "jb 0x0000000000000015", "lea r14, [r14+0x390]", "popfq"}),
           "it runs the imul, then adds the gap when the product reaches 27 records, keeping the flags");
    const uint8_t imul32[] = {0x6b, 0xc8, 0x70};
    s = stub::index(imul32, sizeof imul32, RECORDS, RECORDS_GAP);
    expect(s.ok && same(listing(s), {"imul ecx, eax, 0x70", "pushfq", "cmp ecx, 0xBD0", "jb 0x0000000000000012",
                                     "lea ecx, [rcx+0x390]", "popfq"}),
           "a 32-bit imul compares and adds at 32 bits");
    const uint8_t writer[] = {0x48, 0x6b, 0x8e, 0x20, 0x0c, 0x00, 0x00, 0x70};
    s = stub::index(writer, sizeof writer, RECORDS, RECORDS_GAP);
    expect(s.ok && s.original == 8, "an imul of a memory operand is copied as it is");
    const uint8_t other[] = {0x4c, 0x6b, 0xf3, 0x68};
    expect(!stub::index(other, sizeof other, RECORDS, RECORDS_GAP).ok, "an imul by another stride is refused");
    const uint8_t rip[] = {0x48, 0x6b, 0x0d, 0x00, 0x10, 0x00, 0x00, 0x70};
    expect(!stub::index(rip, sizeof rip, RECORDS, RECORDS_GAP).ok, "a rip-relative imul is refused");
    const uint8_t mov[] = {0x48, 0x89, 0xc8};
    expect(!stub::index(mov, sizeof mov, RECORDS, RECORDS_GAP).ok, "an instruction that is no imul is refused");
}

static void scaled_stubs()
{
    const uint8_t read[] = {0x48, 0x8b, 0x84, 0xd1, 0xa0, 0x00, 0x00, 0x00};
    stub::Stub s = stub::scaled(read, sizeof read, CACHE, CACHE_GAP);
    expect(s.ok && s.original == 8 && ends_with_jump_back(s), "the cache read gets a stub that jumps back");
    std::vector<std::string> l = listing(s);
    expect(l.size() == 10 && l[0] == "pushfq" && l[1] == "cmp rdx, 0x1B" && l[3] == "popfq" && l[4] == "lea rcx, [rcx+0x650]" &&
               l[5] == "mov rax, [rcx+rdx*8+0xA0]" && l[6] == "lea rcx, [rcx-0x650]" && l[8] == "popfq" &&
               l[9] == "mov rax, [rcx+rdx*8+0xA0]",
           "ids from 27 run with the base raised by the gap and lowered after, the rest as they are");
    if (l.size() != 10)
        same(l, {});
    const uint8_t into_base[] = {0x48, 0x8b, 0x8c, 0xd1, 0xa0, 0x00, 0x00, 0x00};
    s = stub::scaled(into_base, sizeof into_base, CACHE, CACHE_GAP);
    l = listing(s);
    expect(s.ok && l.size() == 9 && l[5] == "mov rcx, [rcx+rdx*8+0xA0]" && l[6].rfind("jmp", 0) == 0,
           "a read into the base register leaves it as the read set it");
    const uint8_t store[] = {0x48, 0x89, 0x84, 0xd1, 0xa0, 0x00, 0x00, 0x00};
    expect(stub::scaled(store, sizeof store, CACHE, CACHE_GAP).ok, "a store into the cache is handled alike");
    const uint8_t scale4[] = {0x8b, 0x84, 0x91, 0xa0, 0x00, 0x00, 0x00};
    expect(!stub::scaled(scale4, sizeof scale4, CACHE, CACHE_GAP).ok, "an index scaled by another stride is refused");
    const uint8_t same_reg[] = {0x48, 0x8b, 0x84, 0xc0, 0xa0, 0x00, 0x00, 0x00};
    expect(!stub::scaled(same_reg, sizeof same_reg, CACHE, CACHE_GAP).ok, "a base that is also the index is refused");
}

static void step_stubs()
{
    static stub::StepTable table;
    const uint8_t add[] = {0x48, 0x83, 0xc3, 0x70};
    stub::Stub s = stub::step(add, sizeof add, RECORDS, &table);
    std::vector<std::string> l = listing(s);
    expect(s.ok && s.original == 4 && ends_with_jump_back(s), "a record walk's step gets a stub that jumps back");
    expect(l.size() == 22 && l[0] == "add rbx, 0x70" && l[1] == "pushfq" && l[2] == "push rax" && l[4] == "cmp rbx, [rax]" &&
               l[6] == "mov rbx, [rax+0x20]" && l[20] == "pop rax" && l[21] == "popfq",
           "it steps, then swaps a stock end for its extension start from the table");
    if (l.size() != 22)
        same(l, {});
    const uint8_t add_rax[] = {0x48, 0x83, 0xc0, 0x70};
    l = listing(stub::step(add_rax, sizeof add_rax, RECORDS, &table));
    expect(l.size() == 22 && l[2] == "push rcx", "a walk on rax borrows rcx");
    const uint8_t lea[] = {0x48, 0x8d, 0x5b, 0x70};
    expect(stub::step(lea, sizeof lea, RECORDS, &table).ok, "a lea step is handled alike");
    const uint8_t other[] = {0x48, 0x83, 0xc3, 0x68};
    expect(!stub::step(other, sizeof other, RECORDS, &table).ok, "a step of another stride is refused");
}

int main()
{
    index_stubs();
    scaled_stubs();
    step_stubs();
    if (failed) {
        std::printf("extension_stub_test: %d failure(s)\n", failed);
        return 1;
    }
    std::printf("extension_stub_test: ok\n");
    return 0;
}
