// Sacar canciones for the WonderSwan and WonderSwan Color: every song of a game, each to a
// VGM with its loop. The hunt for them (core/song_hunt.h) is the same for every console
// whose games play their music from an interrupt; this is the WonderSwan's part of it: the
// cartridge run on a Color with its processor watched, Start pressed now and then, and its
// sound chip (ports and waveforms) recorded.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/song_hunt.h"

namespace plumws {

class SongRipper {
public:
    using Song = plum::SongHunt::Song;
    using Progress = plum::SongHunt::Progress;
    using Options = plum::SongHunt::Options;

    // False, with the reason in Spanish, if no song was found. `report` says what it found
    // and how, for the curious.
    static bool run(const std::vector<uint8_t>& rom, const Options& options, Progress* progress, std::vector<Song>* songs,
                    std::string* error, std::string* report = nullptr);
    // The song as the console plays it, for an MP3: twice round its loop and then faded out
    // over `fadeSeconds` (or once through, if it ends), as interleaved stereo at `rate`.
    static std::vector<int16_t> render(const Song& song, int rate = 44100, double fadeSeconds = 8);
};

}  // namespace plumws
