// The PC Engine's music as a VGM: the HuC6280 PSG's register writes with the waits between
// them, at VGM's 44100 ticks a second (its command B9, the chip's clock in the header at
// A4). What Sacar canciones writes each song to; vgmrips.net keeps the PC Engine's music in
// the same form, and VGM players play it.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumpce {

class Psg;

class VgmRecorder {
public:
    // Starts at the master clock `clock`, first writing the PSG's registers as they are
    // (each channel's waveform too), so the file sounds the same from its first note.
    void begin(const Psg& psg, uint64_t clock);
    // A write to register `reg` (0-15) at the master clock `clock`.
    void write(uint8_t reg, uint8_t value, uint64_t clock);
    bool recording() const { return recording_; }

    struct Event {
        uint64_t clock;  // master clocks (21.48 MHz)
        uint8_t reg, value;
    };
    const std::vector<Event>& events() const { return events_; }
    uint64_t startClock() const { return start_; }

    struct Tag {
        std::string title, game, notes;
    };
    // The file, gzip-compressed (.vgz): its events up to the clock `end`, looping back to
    // `loop` (a clock, 0 for none).
    std::vector<uint8_t> finish(const Tag& tag, uint64_t end, uint64_t loop) const;

private:
    bool recording_ = false;
    uint64_t start_ = 0;
    std::vector<Event> events_;
};

// Whether `file` (a .vgm or .vgz) is a PC Engine one: a VGM with the HuC6280's clock.
bool isPcEngineVgm(const std::vector<uint8_t>& file);
// Plays a PC Engine VGM for `seconds` (once through when 0; else round its loop as long as
// it takes), as interleaved stereo at `rate`. False, with why, if it is not one.
bool renderVgm(const std::vector<uint8_t>& file, double seconds, int rate, std::vector<int16_t>* pcm, std::string* error);

}  // namespace plumpce
