// The WonderSwan's music as a VGM: the sound chip's port writes (command BC, the port less
// 0x80) and the writes to the RAM its waveforms are in (command C6, the offset big-endian),
// with the waits between them at VGM's 44100 ticks a second and the chip's clock in the
// header at C0. What Sacar canciones writes each song to; VGM players play it.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plumws {

class Sound;

class VgmRecorder {
public:
    // Starts at the processor's cycle `clock`, first writing the chip's ports and the 64
    // bytes of its waveforms (from `ram`, where port 0x8F says), so the file sounds the
    // same from its first note.
    void begin(const Sound& sound, const uint8_t* ram, uint64_t clock);
    // A write to port 0x80 + `reg`; and to the RAM at `offset` (only those to the
    // waveforms are kept: the RAM `ram`, for when port 0x8F moves them).
    void port(uint8_t reg, uint8_t value, const uint8_t* ram, uint64_t clock);
    void memory(uint16_t offset, uint8_t value, uint64_t clock);
    bool recording() const { return recording_; }
    void stop() { recording_ = false; }

    struct Event {
        uint64_t clock;   // processor cycles (3.072 MHz)
        bool memory;      // a RAM write (C6), else a port (BC)
        uint16_t where;   // the offset in RAM, or the port less 0x80
        uint8_t value;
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
    void waves(const uint8_t* ram, uint64_t clock);
    bool recording_ = false;
    uint64_t start_ = 0;
    uint16_t waveBase_ = 0;
    std::vector<Event> events_;
};

// Whether `file` (a .vgm or .vgz) is a WonderSwan one: a VGM with its clock at C0.
bool isWonderSwanVgm(const std::vector<uint8_t>& file);
// Plays a WonderSwan VGM for `seconds` (once through when 0; else round its loop as long as
// it takes), as interleaved stereo at `rate`. False, with why, if it is not one.
bool renderVgm(const std::vector<uint8_t>& file, double seconds, int rate, std::vector<int16_t>* pcm, std::string* error);

}  // namespace plumws
