#include "buttons.h"

#include "frontend/input.h"

namespace plum {

const PadLayout& padLayout() {
    static_assert(static_cast<int>(plumemu::PadSlot::Count) == InputConfig::kButtons);
    // Names used in the [keyboard] / [gamepad] sections of the .ini file, plumsg's (iniName()
    // reads the Spanish ones its older versions wrote). On the pad by where they are: a Mega
    // Drive pad's A B C along the bottom of an Xbox pad's face (X A B) and X Y Z above them
    // (LB Y RB), so a Super Nintendo's B A, Y X and L R land where they are on its own pad.
    // The back button is Mode (Select on Nintendo's), so the right stick's click switches
    // the pseudo-3D view.
    static const PadLayout kLayout{
        {"up", "down", "left", "right", "a", "b", "c", "start", "x", "y", "z", "mode"},
        {SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_A, SDL_SCANCODE_S,
         SDL_SCANCODE_D, SDL_SCANCODE_RETURN, SDL_SCANCODE_Q, SDL_SCANCODE_W, SDL_SCANCODE_E, SDL_SCANCODE_RSHIFT},
        {SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_LEFT,
         SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B,
         SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_Y,
         SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_BACK},
        SDL_CONTROLLER_BUTTON_RIGHTSTICK,
    };
    return kLayout;
}

}  // namespace plum
