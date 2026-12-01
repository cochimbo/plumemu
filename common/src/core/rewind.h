#pragma once

#include "plum.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace plum {

// The last few seconds of play as quick savestates, one per frame, so the game can
// run backwards. When it is full the oldest snapshot goes; it never holds more than
// `maxFrames` snapshots or `maxBytes` bytes.
class RewindBuffer {
public:
    void setLimits(size_t maxFrames, size_t maxBytes);
    size_t maxFrames() const { return maxFrames_; }

    void push(std::vector<uint8_t> state);
    // Takes the newest snapshot out; false when there is none left.
    bool pop(std::vector<uint8_t>& state);
    void clear();

    size_t size() const { return states_.size(); }
    bool empty() const { return states_.empty(); }
    size_t bytes() const { return bytes_; }

private:
    void trim();

    std::deque<std::vector<uint8_t>> states_;
    size_t bytes_ = 0;
    size_t maxFrames_ = 0;
    size_t maxBytes_ = 0;
};

// Turns a speed (1 normal, 0.5 slow motion, 4 fast forward) into how many console
// frames to run on each tick of the display, which ticks at the console's own rate.
// Fractions carry over, so at 0.5 every other tick runs a frame and at 2.5 the ticks
// alternate between 2 and 3.
class FramePacer {
public:
    int framesForTick(double speed);
    void reset() { carry_ = 0; }

private:
    double carry_ = 0;
};

// The high refresh mode (Vídeo > Refresco alto): with vsync on a monitor at 100 or 120 Hz,
// each console frame is shown on a whole number of refreshes. A console whose rate is near
// a divisor of the monitor's is locked to it, a hair faster or slower (the Neo Geo's 59.18 Hz
// at 60, 1.4% faster, as a 60 Hz monitor with vsync would); one that is not (a PAL game at
// 120 Hz, 2.4 refreshes a frame) runs at its own rate, its frames on 2 or 3 refreshes.
struct RefreshLock {
    int repeats = 0;     // refreshes for each frame, 0 if it does not lock
    double speed = 1.0;  // the console's speed so it does
};
RefreshLock lockToDisplay(double consoleHz, double displayHz);
// The monitor's rate to ask for in fullscreen, twice the console's: 100 Hz for PAL, 120
// for the rest.
int wantedRefresh(double consoleHz);

}  // namespace plum
