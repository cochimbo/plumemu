#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace plum {

// The MP3 of Exportar a MP3 (shine, fixed point), with its ID3 tag.
struct Mp3Tag {
    std::string title, album, artist;
    int track = 0;  // 0 for none
};
// Interleaved stereo at `rate` (44100, 48000 or 32000) to an MP3 at `kbps`, with an
// ID3 tag. Empty if the rate or the bit rate is not one MP3 has.
// The bit rates the editors offer, in kbit/s.
constexpr int kMp3Choices[] = {64, 96, 128, 160, 192, 224, 256, 320};
// The bit rates MP3 (MPEG 1 layer III) has.
bool validMp3Kbps(int kbps);
// How songs are exported to MP3 by the programs without a window (their options --mp3-bitrate,
// --mp3-loops, --mp3-fade and --mp3-max); the editors' Exportar a MP3 has its own (Settings).
struct Mp3Export {
    int kbps = 192;
    int loops = 2;           // times round a song's loop
    double fadeSeconds = 8;  // and its fade out
    double maxSeconds = 600; // the longest, fade included
};
Mp3Export& mp3Export();

std::vector<uint8_t> encodeMp3(const std::vector<int16_t>& stereo, int rate, int kbps, const Mp3Tag& tag);

}  // namespace plum
