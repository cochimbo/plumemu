#include "frontend/neogeo_music.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <vector>

#include "core/i18n.h"

namespace plumemu {

namespace fs = std::filesystem;

int ripNeoGeoSongs(const std::string& soundFolder, const std::string& game, const std::string& bios, plumneo::BiosKind kind,
                   plumneo::SongRipper::Progress* progress, std::string* error) {
    const std::string biosPath = !bios.empty() ? bios : plumneo::findBiosBeside(game);
    if (biosPath.empty()) {
        if (error) *error = tr("los juegos de Neo Geo necesitan su BIOS (neogeo.zip): indícala en Consola > BIOS");
        return 0;
    }
    plumneo::Bios b;
    plumneo::RomSet set;
    if (!plumneo::readBios(biosPath, kind, b, error) || !plumneo::readRomSet(game, set, error)) return 0;
    std::vector<plumneo::SongRipper::Song> songs;
    const bool ok = plumneo::SongRipper::run(set, b, {}, progress, &songs, error);
    if (progress && progress->cancel) return -1;
    if (!ok) return 0;
    const std::string dir = soundFolder + "tracks/" + fs::u8path(game).stem().u8string() + "/";
    std::error_code ec;
    fs::create_directories(fs::u8path(dir), ec);
    // Those of an earlier time go: the ones found now replace them.
    for (int n = 1; n < 1000; ++n) fs::remove(fs::u8path(dir + trf("Canción %02d", n) + ".vgz"), ec);
    int saved = 0;
    for (size_t i = 0; i < songs.size(); ++i) {
        std::ofstream out(fs::u8path(dir + trf("Canción %02d", static_cast<int>(i + 1)) + ".vgz"), std::ios::binary);
        out.write(reinterpret_cast<const char*>(songs[i].vgz.data()), static_cast<std::streamsize>(songs[i].vgz.size()));
        if (out) ++saved;
    }
    return saved;
}

NeoGeoSongJob::~NeoGeoSongJob() { stop(); }

void NeoGeoSongJob::start(const std::string& soundFolder, const std::string& game, const std::string& bios,
                          plumneo::BiosKind kind) {
    stop();
    progress_ = std::make_unique<plumneo::SongRipper::Progress>();
    done_ = false;
    saved_ = 0;
    error_.clear();
    game_ = game;
    thread_ = std::thread([this, soundFolder, game, bios, kind] {
        saved_ = ripNeoGeoSongs(soundFolder, game, bios, kind, progress_.get(), &error_);
        done_ = true;
    });
}

void NeoGeoSongJob::stop() {
    if (!thread_.joinable()) return;
    progress_->cancel = true;
    thread_.join();
    done_ = false;  // a stopped one says nothing
}

float NeoGeoSongJob::fraction() const {
    if (!progress_) return 0;
    return static_cast<float>(progress_->step.load()) / static_cast<float>(std::max(1, progress_->steps.load()));
}

bool NeoGeoSongJob::finished(int* saved, std::string* error) {
    if (!thread_.joinable() || !done_) return false;
    thread_.join();
    done_ = false;
    *saved = saved_;
    *error = error_;
    return true;
}

}  // namespace plumemu
