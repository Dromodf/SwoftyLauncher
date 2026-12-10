#pragma once

#include "core/capacity/relocate_logic.hpp"

#include <cstdint>
#include <span>

namespace swofty_core::capacity {

// Every relocation plan the core applies, in order (plans.cpp).
std::span<const Plan *const> plans();

// True once the plan was applied in this process.
bool applied(const Plan &p);

// Where the owner byte at old_offset lives: its new offset when the plan was applied and moved it, else old_offset.
uint32_t offset_of(const Plan &p, uint32_t old_offset);

// An image owner's core block (0 for a heap owner or a plan that was not applied).
uint64_t block_of(const Plan &p);

}
