// Sacar canciones for the Neo Geo: every song of a game, each to a VGM with its loop.
//
// The Neo Geo makes this easier than the other consoles: every game asks its sound
// program for a song the same way, writing the song's number to 0x320000, which the Z80
// takes with an interrupt. So the game boots (with its BIOS) until its sound program is
// running, and from there, with the 68000 stopped, the ripper sends every number in turn:
// first 3 (the sound program's reset, which the BIOS sends too), then the number. What
// sounds for a while is recorded until it repeats (its loop) or ends; the short sounds
// (the game's effects and voices) and what repeats an earlier song are left out.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "game_file.h"
#include "vgm.h"

namespace plumneo {

// Finds where a song starts again from its notes, for the sound programs whose memory never
// comes back the same (Metal Slug's: it gives each note the next free channel, and its tempo
// is not a whole number of the timer's ticks). A note is a key-on, of the FM (its block and
// frequency), the ADPCM-A or the ADPCM-B (its sample), whatever channel plays it: the notes
// from one the same as from an earlier one, each at the same time after it (give or take a
// little) or among the few around, for once and a half as long as between them (at most
// half a minute more). Shorter than 4 s is no loop.
class NoteLoopFinder {
public:
    struct Loop {
        uint64_t start = 0, end = 0;  // clocks of the chip
    };
    // Every write to the chip, in order.
    void write(const VgmRecorder::Event& e);
    // `now`: the chip's clock.
    bool look(uint64_t now, Loop* loop);

private:
    struct Note {
        uint64_t clock, key;
    };
    struct Pending {
        uint32_t p, q, next;  // the earlier note, the later, and the next to compare
    };
    static constexpr double kChipHz = 8000000.0;
    static constexpr double kMinLoop = 4;
    static constexpr uint64_t kSlack = 160000;  // 20 ms
    static constexpr size_t kAround = 4;       // notes at the same time may come in another order
    void add(uint64_t clock, uint64_t key) { notes_.push_back({clock, key}); }
    // The note `i` the same as one around `j`, a period earlier.
    bool matches(size_t i, size_t j, uint64_t period) const;
    std::array<uint8_t, 0x200> regs_{};
    std::vector<Note> notes_;
    std::unordered_map<uint64_t, std::vector<uint32_t>> byKey_;
    size_t indexed_ = 0;
    std::vector<Pending> pending_;
};

class SongRipper {
public:
    struct Song {
        int number = 0;  // what the sound program was sent for it
        std::vector<uint8_t> vgz;
        double seconds = 0, loopSeconds = 0;  // loopSeconds 0: it ends
    };
    // For a thread of its own: how far it is, read from another, and a way to stop it.
    struct Progress {
        std::atomic<int> step{0}, steps{1};
        std::atomic<int> found{0};
        std::atomic<bool> cancel{false};
    };
    struct Options {
        double bootSeconds = 15;  // how long the game runs before its sound program is asked
        double probeSeconds = 4;  // how long a number may stay quiet before it is left
        double minSeconds = 6;    // what sounds for less is an effect, not a song
        double maxSeconds = 300;  // the longest a song is recorded, without a loop
        int first = 0x04, last = 0xFF;  // the numbers tried (0-3 are the sound program's own)
    };

    // False, with the reason in Spanish, if no song was found. `report` says what it found
    // and how, for the curious.
    static bool run(const RomSet& set, const Bios& bios, const Options& options, Progress* progress,
                    std::vector<Song>* songs, std::string* error, std::string* report = nullptr);
    // The song as the console plays it, for an MP3: twice round its loop and then faded out
    // over `fadeSeconds` (or once through, if it ends), as interleaved stereo at `rate`.
    static std::vector<int16_t> render(const Song& song, int rate = 44100, double fadeSeconds = 8);
};

}  // namespace plumneo
