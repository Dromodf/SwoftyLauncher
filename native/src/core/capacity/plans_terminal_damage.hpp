#pragma once

#include "core/capacity/relocate_logic.hpp"

#include <cstddef>

namespace swofty_core::capacity::terminal_damage {

// The terminal damage plan (plans_terminal_damage.cpp).
extern const Plan plan;

// Its one extension, the records of ids 27 to VEHICLES - 1, as an index into plan.extensions.
inline constexpr size_t EXT_RECORDS = 0;

}
