#pragma once

// The names a client and a bot's rules call the buttons by.
#include <string>
#include <vector>

#include "core/pad_state.h"

namespace plumemu {
namespace mcp {

// "up", "a", "start"...: every button name set_input takes (and mouse_left/right/middle).
const std::vector<std::string>& buttonNames();
// Presses what `names` lists on `pad`; false (and which name) if one is not a button.
bool pressButtons(plum::PadState& pad, const std::vector<std::string>& names, std::string* bad);
// What is pressed on `pad`, by those names.
std::vector<std::string> pressedButtons(const plum::PadState& pad);

}  // namespace mcp
}  // namespace plumemu
