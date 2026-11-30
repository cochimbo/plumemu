// Sacar canciones for the PC Engine's HuCards: every song of a game, each to a VGM with its
// loop.
//
// The PC Engine has no one way of asking for a song: each game's sound program (most of
// them play from an interrupt, the screen's or the timer's) has its own. So the game runs
// for a while, its Run button pressed now and then, while the ripper watches what its main
// program does: the routines it calls with a number in a register, and the bytes of RAM
// it writes that the interrupts then read. Each of those is tried from a moment before the
// game first used it, with a few numbers and only the interrupts running; the one that
// makes the most different sounds is how the game asks. Then every number is asked for in
// turn: what sounds for a while is recorded until the sound program's memory repeats (its
// loop) or the sound ends; the short sounds and what repeats an earlier song are left out.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace plumpce {

class SongRipper {
public:
    struct Song {
        int number = 0;  // what the game was asked for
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
        double watchSeconds = 40;  // how long the game runs while it is watched
        double probeSeconds = 3;   // how long a number may stay quiet before it is left
        double minSeconds = 6;     // what sounds for less is an effect, not a song
        double maxSeconds = 300;   // the longest a song is recorded, without a loop
        std::string game;          // its name, for the files' tags
    };

    // False, with the reason in Spanish, if no song was found. `report` says what it found
    // and how, for the curious.
    static bool run(const std::vector<uint8_t>& rom, const Options& options, Progress* progress, std::vector<Song>* songs,
                    std::string* error, std::string* report = nullptr);
    // The song as the console plays it, for an MP3: twice round its loop and then faded out
    // over `fadeSeconds` (or once through, if it ends), as interleaved stereo at `rate`.
    static std::vector<int16_t> render(const Song& song, int rate = 44100, double fadeSeconds = 8);
};

}  // namespace plumpce
