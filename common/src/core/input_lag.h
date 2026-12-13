#pragma once

// Measuring a game's own input lag: how many frames go by between a button being held
// and the first picture that shows it. It is RetroArch's frame-advance method done by
// the program: from the same moment, the game runs once with the pad at rest and once
// with a button held, and the first frame whose picture differs says the lag (0: the
// first frame run with the button already shows it). Each console runs the same frames
// the same way from a savestate, so the answer is the same every time.
//
// What it gives is the lag of the game as the console runs it (which run-ahead takes
// away), not the program's own (the window, the monitor), which is the same for every
// game. A game reads its pad at one moment of its frame, so the answer can change by a
// frame with the moment the button is pressed: it is measured from a few frames in a row
// (phases), and the smallest is the frames run-ahead can safely take away.
#include <cstdint>
#include <string>
#include <vector>

#include "core/console_base.h"

namespace plum {

struct InputLagOptions {
    // How many frames to wait for a reaction before giving up on a button.
    int maxFrames = 12;
    // How many starting frames in a row to measure from (each one frame later).
    int phases = 6;
    // The buttons to try, by name (for the report) and pad; empty: the cross and the
    // console's usual buttons (A, B, C, X, Y, Start).
    struct Button {
        std::string name;
        PadState pad;
    };
    std::vector<Button> buttons;
};

struct InputLagResult {
    // False when the console could not save or load its state (nothing was measured).
    bool ok = false;
    // The game ran differently twice with the pad at rest (a random number from the
    // clock, a console that cannot go back exactly): the numbers are not to be trusted.
    bool nondeterministic = false;
    // Per phase: the frames until the first button shows (-1 none reacted within
    // maxFrames), and that button's name.
    std::vector<int> lag;
    std::vector<std::string> fastestButton;
    // Per button (in the options' order, or the default list's): its smallest lag over the
    // phases, -1 if it never showed.
    std::vector<std::string> buttonNames;
    std::vector<int> buttonLag;
    // Over the phases that reacted: the smallest, the largest and the average. -1 / 0 if
    // nothing reacted.
    int minLag = -1, maxLag = -1;
    double averageLag = 0;
    // The run-ahead frames that take the lag away without going past it: minLag (0 if
    // nothing reacted).
    int recommendedRunAhead() const { return minLag > 0 ? minLag : 0; }
};

// The default buttons tried: up, down, left, right, A, B, C, X, Y, L, R, Start.
std::vector<InputLagOptions::Button> defaultLagButtons();

// Measures from where the console is now and leaves it there again (its state saved and
// loaded back, its pending sound dropped, the pads at rest).
InputLagResult measureInputLag(ConsoleBase& console, const InputLagOptions& options = {});

// A hash of the picture the console shows (its visible pixels), to compare frames.
uint64_t pictureHash(const VideoFrame& frame);

}  // namespace plum
