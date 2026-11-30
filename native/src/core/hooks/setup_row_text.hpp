#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The setup screen's row text over the game's number formatter (setup_layout_hooks.cpp).
//
// Each of the nine row slots of garage_monitor_car_settings.ui shows its entry's `value_str` leaf, and the slot's number
// formatter element (UIVF `value_format`) writes that leaf from the entry's `value` and `value_format` unit every time
// the value changes or the slot is bound to another entry, a frame or more after the core wrote its own text. So the
// core keeps the text of each row it controls here, and after a formatter publishes it writes the text back when the
// formatter's output is `value_str` of one of those entries.

namespace swofty_core::hooks::setup_row_text {

// One controlled row: where the setup view model keeps the entry's node holder, the node it held when the text was
// written, the text and the slider.
struct Row {
    uintptr_t slot = 0, node = 0;
    std::string text;
    int slider = -1;
};

// The formatter's output path is the single relative name `leaf` (a VM path keeps each name as its djb2 hash).
inline bool writes_leaf(uint64_t first, uint8_t count, uint8_t absolute, uint32_t leaf)
{
    return count == 1 && !absolute && first == uint64_t(leaf);
}

// The row whose entry is `node`, provided the view model slot still holds that node (`node_of(slot, out)` reads it), so
// a row of a view model that is gone never matches; nullptr otherwise.
template <class NodeOf> const Row *row_for(const std::vector<Row> &rows, uintptr_t node, NodeOf node_of)
{
    if (!node)
        return nullptr;
    for (const auto &r : rows) {
        uintptr_t live = 0;
        if (r.node == node && node_of(r.slot, live) && live == node)
            return &r;
    }
    return nullptr;
}

}
