#pragma once

#include <cstdint>

#include "core/pad_state.h"

namespace plumnin {

// PadState (core/pad_state.h): the Super Nintendo's pad reads the cross, A, B, X, Y, L,
// R, Select and Start; the Game Boy and the NES the cross, A, B, Select and Start.

// What is plugged into a port: a pad, nothing, or a light gun: the NES's Zapper or the
// Super Nintendo's Super Scope (each console only sees its own; to the other it is no
// pad). A console with no second port (the Game Boy) ignores the second.
enum class PadType : uint8_t { Pad = 0, None = 1, Zapper = 2, SuperScope = 3 };
constexpr int kPadTypes = 4;
inline bool isLightGun(PadType t) { return t == PadType::Zapper || t == PadType::SuperScope; }

// Where a light gun points and what is held on it. x and y are pixels of the console's
// picture (0..255 across, 0..223 or 0..238 down); anywhere else, as when the trigger is
// pulled off the screen, the gun sees no light. The Zapper only has the trigger; the
// Super Scope also has Cursor, the Turbo switch and Pause.
struct GunState {
    int x = -1, y = -1;
    bool trigger = false, cursor = false, turbo = false, pause = false;
    bool onScreen(int width, int height) const { return x >= 0 && y >= 0 && x < width && y < height; }
};

}  // namespace plumnin
