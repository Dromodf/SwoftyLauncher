#include "core/capacity/plans_pit.hpp"
#include "core/capacity/relocate.hpp"

namespace swofty_core::capacity {

namespace {

// The pit manager plan joins once the hooks it needs are in (pit_lane.cpp).
constexpr const Plan *PLANS[] = {&pit::system_plan};

}

std::span<const Plan *const> plans() { return PLANS; }

}
