#pragma once

#include <cstdint>

namespace runtime::param_studio_slots {

// The ParameterStudioSystem's vehicle slots (+0xa0, 0x290 bytes each).
constexpr uint32_t SLOTS = 32;

constexpr bool runs(uint32_t id, uint64_t position) { return id < SLOTS && position < SLOTS; }

}
