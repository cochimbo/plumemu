// Sacar canciones for a Neo Geo game, as the instrument editors do for Sega's and
// Nintendo's: its songs into sound/tracks/<game>/, "Canción 01.vgz" and on.
#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <thread>

#include "../../../neogeo/src/core/game_file.h"
#include "../../../neogeo/src/core/songs.h"

namespace plumemu {

// `soundFolder` is sound/, ending in a separator; the BIOS is the one chosen (`bios`, empty:
// the one beside the game) of that kind. The songs of an earlier time there go. How many
// were saved, -1 if it was stopped (with nothing saved); 0 and why in *error if none.
int ripNeoGeoSongs(const std::string& soundFolder, const std::string& game, const std::string& bios, plumneo::BiosKind kind,
                   plumneo::SongRipper::Progress* progress, std::string* error);

// Sacar canciones of one game, on a thread of its own (the Sonido menu's, for the Neo Geo
// game being played).
class NeoGeoSongJob {
public:
    NeoGeoSongJob() = default;
    ~NeoGeoSongJob();  // stops it
    NeoGeoSongJob(const NeoGeoSongJob&) = delete;
    NeoGeoSongJob& operator=(const NeoGeoSongJob&) = delete;

    void start(const std::string& soundFolder, const std::string& game, const std::string& bios, plumneo::BiosKind kind);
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
