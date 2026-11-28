#pragma once

#include <array>
#include <cstdint>

#include "plum.h"

namespace plum {

// The buttons of one pad, true while held: every button of the pads the programs
// emulate. Each console reads the ones its pad has: the Mega Drive the cross, A, B, C,
// X, Y, Z, Start and Mode; the Super Nintendo the cross, A, B, X, Y, L, R, Select and
// Start; the Game Boy and the NES the cross, A, B, Select and Start.
struct PadState {
    bool up = false, down = false, left = false, right = false;
    bool a = false, b = false, c = false;
    bool x = false, y = false, z = false;
    bool l = false, r = false;
    bool start = false, select = false, mode = false;
    // A light gun this player holds: where it points, in pixels of the console's picture
    // (-1, -1 off it), and the mouse's buttons (left, right, middle), which each console
    // gives its gun's own meaning. Netplay sends them with the buttons, so the other side
    // runs the same shots.
    int16_t aimX = -1, aimY = -1;
    bool mouseLeft = false, mouseRight = false, mouseMiddle = false;
};

// The program's pad as 12 buttons, in the order netplay sends them (packPad): the
// cross first. Each program defines it (core/system.cpp).
using PadButtons = std::array<bool PadState::*, 12>;
const PadButtons& padButtons();

}  // namespace plum
