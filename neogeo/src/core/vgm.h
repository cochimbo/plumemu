// The Neo Geo's music as a VGM: the YM2610's register writes with the waits between them,
// at VGM's 44100 ticks a second, and the pieces of the V ROMs its ADPCM channels play
// (VGM's data blocks 0x82 and 0x83). What Sacar canciones writes each song to; vgmrips.net
// keeps the Neo Geo's music in the same form, and VGM players (VGMPlay, foobar2000 with
// its VGM plugin) play it.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumneo {

class Ym2610;

class VgmRecorder {
public:
    // Starts at the chip's clock now, first writing its registers as they are (but its
    // timers and key-ons), so the file sounds the same from its first note.
    void begin(const Ym2610& ym);
    // A write to register `reg` of port `port` (0 or 1), at the chip's clock `clock`.
    void write(int port, uint8_t reg, uint8_t value, uint64_t clock);
    bool recording() const { return recording_; }

    struct Event {
        uint64_t clock;  // of the YM2610's 8 MHz
        uint8_t port, reg, value;
    };
    const std::vector<Event>& events() const { return events_; }
    // The events before `count` stay; the rest go.
    void truncate(size_t count) { events_.resize(count < events_.size() ? count : events_.size()); }
    uint64_t startClock() const { return start_; }

    struct Tag {
        std::string title, game, notes;
    };
    // The file, gzip-compressed (.vgz): its events up to the clock `end`, looping back to
    // `loop` (a clock, 0 for none). `romA` and `romB` are the V ROMs (romB empty: the same as
    // romA); only the parts of them the song plays go in.
    std::vector<uint8_t> finish(const Tag& tag, uint64_t end, uint64_t loop, const std::vector<uint8_t>& romA,
                                const std::vector<uint8_t>& romB) const;

private:
    bool recording_ = false;
    uint64_t start_ = 0;
    std::vector<Event> events_;
};

// Plays a Neo Geo VGM (or .vgz) on the YM2610 for `seconds` (its length when 0, once),
// as interleaved stereo at `rate`. False, with why, if it is not one.
bool renderVgm(const std::vector<uint8_t>& file, double seconds, int rate, std::vector<int16_t>* pcm, std::string* error);

}  // namespace plumneo
