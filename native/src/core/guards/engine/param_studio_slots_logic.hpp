#pragma once

#include <cstdint>

namespace runtime::param_studio_slots {

// The ParameterStudioSystem's vehicle slots (+0xa0, 0x290 bytes each).
constexpr uint32_t SLOTS = 32;

constexpr bool has_slot(uint32_t id) { return id < SLOTS; }

}
