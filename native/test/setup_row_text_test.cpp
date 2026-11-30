// Host-native unit test for core/hooks/setup_row_text.hpp: which formatter output is a controlled row's value text,
// and that a row only matches while its view model slot still holds the entry node.

#include "core/hooks/setup_row_text.hpp"

#include "core/frontend/name_hash.hpp"

#include <cstdio>
#include <map>

namespace rt = swofty_core::hooks::setup_row_text;

static int failed = 0;
static void expect(bool ok, const char *what)
{
    std::printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        failed++;
}

int main()
{
    constexpr uint32_t value_str = frontend::name_hash::djb2("value_str");
    expect(value_str == 0xba4138dau, "value_str hashes as the scene's dbentry does");
    expect(rt::writes_leaf(value_str, 1, 0, value_str), "a formatter writing value_str is the row's");
    expect(!rt::writes_leaf(frontend::name_hash::djb2("min_value_str"), 1, 0, value_str), "min_value_str is not");
    expect(!rt::writes_leaf(value_str, 2, 0, value_str), "a longer path is not");
    expect(!rt::writes_leaf(value_str, 1, 1, value_str), "an absolute path is not");
    expect(!rt::writes_leaf(uint64_t(value_str) | 0x100000000ull, 1, 0, value_str), "an index segment is not");

    std::map<uintptr_t, uintptr_t> slots{{0x1000, 0xa0}, {0x2000, 0xb0}};
    auto node_of = [&](uintptr_t slot, uintptr_t &out) {
        auto it = slots.find(slot);
        if (it == slots.end())
            return false;
        out = it->second;
        return true;
    };
    std::vector<rt::Row> rows{{0x1000, 0xa0, "Standard"}, {0x2000, 0xb0, "Balanced"}};
    const rt::Row *r = rt::row_for(rows, 0xb0, node_of);
    expect(r && r->text == "Balanced", "the row of the scope's node is found");
    expect(!rt::row_for(rows, 0xc0, node_of), "a node no row controls is not");
    expect(!rt::row_for(rows, 0, node_of), "no node is not");
    slots[0x2000] = 0xd0;
    expect(!rt::row_for(rows, 0xb0, node_of), "a row whose slot now holds another node is not");
    slots.erase(0x1000);
    expect(!rt::row_for(rows, 0xa0, node_of), "a row whose slot cannot be read is not");

    std::printf("%s\n", failed ? "FAILED" : "all passed");
    return failed ? 1 : 0;
}
