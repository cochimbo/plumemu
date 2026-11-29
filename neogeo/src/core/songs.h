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

#include <atomic>
#include <string>
#include <vector>

#include "game_file.h"

namespace plumneo {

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
};

}  // namespace plumneo
