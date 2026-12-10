#include "core/capacity/plans_vehicle_system.hpp"
#include "core/capacity/relocate.hpp"
#include "core/capacity/vehicle_table.hpp"

namespace swofty_core::capacity {

namespace {

constexpr const Plan *PLANS[] = {&vehicle_table_plan, &vehicle_system::plan};

}

std::span<const Plan *const> plans() { return PLANS; }

}
