#include "core/capacity/plans_pit_crew.hpp"
#include "core/capacity/plans_terminal_damage.hpp"
#include "core/capacity/relocate.hpp"
#include "core/capacity/vehicle_table.hpp"

namespace swofty_core::capacity {

namespace {

constexpr const Plan *PLANS[] = {&vehicle_table_plan, &terminal_damage::plan, &pit::crew_plan};

}

std::span<const Plan *const> plans() { return PLANS; }

}
