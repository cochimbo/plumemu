#pragma once

// Who drives a player's pad. The session asks each player's controller for the pad of every
// frame before it runs the frame, so a controller is the one place that decides what a
// player does:
//  - ManualController: what the MCP client asked for (set_input, press): held until changed,
//    or for a number of frames. This is how an LLM plays player 2 in "slow mode", a few
//    seconds per decision.
//  - later, a bot (a function of the console's RAM that decides on every frame, running
//    inside the emulator, never through the MCP): it implements the same interface.
#include <cstdint>

#include "core/console_base.h"
#include "core/pad_state.h"

namespace plumemu {
namespace mcp {

class PlayerController {
public:
    virtual ~PlayerController() = default;
    // "manual", "bot:<name>"...: what get_info says drives the player.
    virtual const char* kind() const = 0;
    // The pad for the frame about to run. `console` is between frames, so a bot can read its memory.
    virtual plum::PadState next(plum::ConsoleBase& console) = 0;
    // The pad of the last next(), for get_info.
    virtual const plum::PadState& last() const = 0;
};

class ManualController : public PlayerController {
public:
    const char* kind() const override { return "manual"; }
    // Holds `pad` for `frames` frames and then lets go; frames < 0: until set again.
    void set(const plum::PadState& pad, long frames) {
        pad_ = pad;
        remaining_ = frames;
        if (frames == 0) pad_ = plum::PadState();
    }
    void release() { set(plum::PadState(), -1); }
    plum::PadState next(plum::ConsoleBase&) override {
        last_ = pad_;
        if (remaining_ > 0 && --remaining_ == 0) pad_ = plum::PadState();
        return last_;
    }
    const plum::PadState& last() const override { return last_; }
    const plum::PadState& held() const { return pad_; }

private:
    plum::PadState pad_, last_;
    long remaining_ = -1;
};

}  // namespace mcp
}  // namespace plumemu
