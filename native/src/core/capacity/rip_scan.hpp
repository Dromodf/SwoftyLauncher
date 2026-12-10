#pragma once

#include "core/capacity/relocate_logic.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace swofty_core::capacity {

// One instruction a plan's scans found: its start and the index of the scan in the plan.
struct ScanHit {
    uint64_t at = 0;
    uint32_t scan = 0;
};

// Runs the scans of every plan in one pass over the game's code section and logs "[cap] scans: <n> hits in <ms> ms"
// (nothing when no plan scans). relocate.cpp calls it once, before the first plan applies.
void run_scans(std::span<const Plan *const> plans);

// Plan p's hits when each of its scans confirmed exactly the count listed for this build; else nullptr and *why says
// what refused it.
const std::vector<ScanHit> *scan_hits(const Plan &p, const char **why);

// The site name a scan's hits carry in the plan's lines: "<plan>.scan+0x<offset>".
const char *scan_site(const Plan &p, uint32_t scan);

// Decodes the game instruction at `at` (relocate.cpp).
bool decode(uint64_t at, Decoded &d);

}
