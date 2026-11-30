// The music of Game Boy Advance games: most of them play it with Nintendo's sound driver,
// the "m4a" (MusicPlayer2000, "Sappy" to those who rip it). Its songs are not the sound
// the chip made but scores: tracks of notes, each with its instrument from a voice group
// (samples, the Game Boy's square, wave and noise channels, key splits and drum kits). So
// their songs come out as they are: each a standard MIDI file, its instruments a SoundFont
// (one for the whole game, each song's voice group a bank of it), and an MP3 played here
// as the console would, without running the game at all.
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace plumnin::m4a {

// The table of the game's songs: where it is (an address of the cartridge, 08xxxxxx) and
// how many entries it has (empty ones included). Found by the driver's code that reads it
// or, without it, by the shape of the table itself. False if the game has none.
bool findSongTable(const std::vector<uint8_t>& rom, uint32_t* address, int* count);

struct Song {
    int number = 0;          // its entry in the table, what the game asks for
    uint32_t header = 0;     // its header's address
    uint32_t voiceGroup = 0;  // its instruments'
    int tracks = 0;
    int player = 0;          // which of the driver's music players plays it
    double seconds = 0;      // to its end, or to the end of its loop the first time
    double loopStart = 0;    // where its loop starts (seconds); loopSeconds 0: it ends
    double loopSeconds = 0;
};

// The songs of a game that are music: those that loop, and the long ones on a few tracks
// (sound effects and jingles left out), each once (the table repeats many). False, and
// why in Spanish, if none.
bool findSongs(const std::vector<uint8_t>& rom, std::vector<Song>* songs, std::string* error);

// The song as a standard MIDI file (format 1, 24 ticks a quarter note as the driver's):
// a track for each of its own, the tempo, and its loop played once between the markers
// "loopStart" and "loopEnd". Its instruments are the programs of `bank` (its voice group's
// in soundFont()), on channels 1-9 and 11-16: the tenth is left alone.
std::vector<uint8_t> songMidi(const std::vector<uint8_t>& rom, const Song& song, int bank, const std::string& title);

// The voice groups of `songs` in the order they first appear: the SoundFont's banks.
std::vector<uint32_t> voiceGroups(const std::vector<Song>& songs);
// The instruments `songs` play as a SoundFont 2: bank i voiceGroups()'s i-th group, its
// program n the group's instrument n (samples, the Game Boy's channels, key splits and
// drum kits).
std::vector<uint8_t> soundFont(const std::vector<uint8_t>& rom, const std::vector<Song>& songs, const std::string& name);

// How a song is played to an MP3: its start, `loops` times round its loop and then a fade.
struct Render {
    int rate = 44100;
    int loops = 2;
    double fadeSeconds = 8;
    double maxSeconds = 600;
};
// The song as the console plays it (interleaved stereo at how.rate) into `out`. False if
// `cancel` stopped it.
bool renderSong(const std::vector<uint8_t>& rom, const Song& song, const Render& how, std::vector<int16_t>* out,
                const std::atomic<bool>* cancel = nullptr);

}  // namespace plumnin::m4a
