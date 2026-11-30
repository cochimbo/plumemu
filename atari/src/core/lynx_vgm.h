// The Lynx's music as a VGM: the writes to Mikey's sound registers (FD20-FD50, command 40
// with the register's low byte), with the waits between them at VGM's 44100 ticks a second
// and Mikey's clock in the header at E4 (VGM 1.72). What Sacar canciones writes each song to;
// VGM players play it.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumatari {

class Lynx;

class LynxVgmRecorder {
public:
    // Starts at the system's tick `clock`, first writing the sound registers as they are, so
    // the file sounds the same from its first note.
    void begin(Lynx& lynx, uint64_t clock);
    // A write to the sound register FD00 + `reg` at the tick `clock`.
    void write(uint8_t reg, uint8_t value, uint64_t clock);
    bool recording() const { return recording_; }
    void stop() { recording_ = false; }

    struct Event {
        uint64_t clock;  // the system's ticks (16 MHz)
        uint8_t reg, value;
    };
    const std::vector<Event>& events() const { return events_; }
    uint64_t startClock() const { return start_; }

    struct Tag {
        std::string title, game, notes;
    };
    // The file, gzip-compressed (.vgz): its events up to the tick `end`, looping back to
    // `loop` (a tick, 0 for none).
    std::vector<uint8_t> finish(const Tag& tag, uint64_t end, uint64_t loop) const;

private:
    bool recording_ = false;
    uint64_t start_ = 0;
    std::vector<Event> events_;
};

// Whether `file` (a .vgm or .vgz) is a Lynx one: a VGM with Mikey's clock at E4.
bool isLynxVgm(const std::vector<uint8_t>& file);
// Plays a Lynx VGM for `seconds` (once through when 0; else round its loop as long as it
// takes), as interleaved stereo at `rate`. False, with why, if it is not one.
bool renderLynxVgm(const std::vector<uint8_t>& file, double seconds, int rate, std::vector<int16_t>* pcm, std::string* error);

}  // namespace plumatari
