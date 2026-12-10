#include "core/capacity/relocate.hpp"
#include "core/capacity/vehicle_table.hpp"

namespace swofty_core::capacity {

namespace {

constexpr const Plan *PLANS[] = {&vehicle_table_plan};

}

std::span<const Plan *const> plans() { return PLANS; }

}
