// Sacar canciones for a Neo Geo game, as the instrument editors do for Sega's and
// Nintendo's: its songs into sound/tracks/<game>/, "Canción 01.vgz", .mp3 and .mid and on,
// with the instruments the MIDIs play with in "Instrumentos.sf2". And for a Game
// Boy Advance one, whose songs are scores: each a MIDI and an MP3, with its instruments; and
// for a PC Engine HuCard, a WonderSwan cartridge or a Lynx one, a .vgz and an MP3 each.
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "../../../neogeo/src/core/game_file.h"
#include "../../../neogeo/src/core/songs.h"

namespace plumemu {

// `soundFolder` is sound/, ending in a separator; the BIOS is the one chosen (`bios`, empty:
// the one beside the game) of that kind. Each song as a .vgz (the chip's writes, with its
// loop), an MP3 and a MIDI (its notes, core/score.h). The songs of an earlier time there go. How many
// were saved, -1 if it was stopped (with nothing saved); 0 and why in *error if none.
int ripNeoGeoSongs(const std::string& soundFolder, const std::string& game, const std::string& bios, plumneo::BiosKind kind,
                   plumneo::SongRipper::Progress* progress, std::string* error);

// How far a Sacar canciones has got, and a way to stop it (the Neo Geo's, for both).
using SongProgress = plumneo::SongRipper::Progress;

// The same for a Game Boy Advance game with Nintendo's sound driver (m4a): each song as
// "Canción 01.mid" (its score) and "Canción 01.mp3" (as the console plays it), and the
// game's instruments as "Instrumentos.sf2", the SoundFont its MIDIs play with. How many were
// saved, -1 if stopped; 0 and why in *error if none.
int ripGbaSongs(const std::string& soundFolder, const std::string& game, SongProgress* progress, std::string* error);

// The same for a PC Engine HuCard: each song as "Canción 01.vgz" (the PSG's writes, with its
// loop) and "Canción 01.mp3" (twice round its loop, faded out). How many were saved, -1 if
// stopped; 0 and why in *error if none.
int ripPceSongs(const std::string& soundFolder, const std::string& game, SongProgress* progress, std::string* error);
// And for a WonderSwan or WonderSwan Color cartridge, the same way.
int ripWonderSwanSongs(const std::string& soundFolder, const std::string& game, SongProgress* progress, std::string* error);
// And for a Lynx cartridge, with the boot ROM at `boot` (lynxboot.img; a BLL program needs
// none).
int ripLynxSongs(const std::string& soundFolder, const std::string& game, const std::string& boot, SongProgress* progress,
                 std::string* error);

// Sacar canciones of one game, on a thread of its own (the Sonido menu's, for the Neo Geo,
// Game Boy Advance, PC Engine, WonderSwan or Lynx game being played).
class NeoGeoSongJob {
public:
    NeoGeoSongJob() = default;
    ~NeoGeoSongJob();  // stops it
    NeoGeoSongJob(const NeoGeoSongJob&) = delete;
    NeoGeoSongJob& operator=(const NeoGeoSongJob&) = delete;

    void start(const std::string& soundFolder, const std::string& game, const std::string& bios, plumneo::BiosKind kind);
    // With `rip` doing it: ripNeoGeoSongs(), ripGbaSongs(), ripPceSongs(), ripWonderSwanSongs() or
    // ripLynxSongs().
    void start(const std::string& game, std::function<int(SongProgress*, std::string*)> rip);
    void stop();
    bool running() const { return thread_.joinable(); }
    const std::string& game() const { return game_; }
    float fraction() const;
    int found() const { return progress_ ? progress_->found.load() : 0; }
    // Once it has ended: true (once), with how many were saved (-1: stopped) and why none.
    bool finished(int* saved, std::string* error);

private:
    std::thread thread_;
    std::unique_ptr<plumneo::SongRipper::Progress> progress_;
    std::atomic<bool> done_{false};
    int saved_ = 0;
    std::string game_, error_;
};

}  // namespace plumemu
