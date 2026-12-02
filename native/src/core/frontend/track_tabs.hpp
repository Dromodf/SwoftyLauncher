#pragma once

#include <cstdint>
#include <string>

// The Time Trial track select's Base / Addon tabs (track_tabs.cpp), run from the track select guard's wrap of the
// screen's command handler.
namespace frontend::track_tabs {

// Resolves the view model calls the tabs make; false with the missing bindings named in `missing`.
bool resolve(std::string &missing);

// Runs a tab command of the Time Trial track select's view model `vm`; true when the command is the tabs' own (or a
// select on an empty tab) and must not reach the game's handler.
bool handled(void *vm, uint32_t hash);

}
