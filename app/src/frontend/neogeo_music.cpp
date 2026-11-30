#include "frontend/neogeo_music.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <vector>

#include "core/i18n.h"
#include "core/mp3_encode.h"
#include "../../../neogeo/src/core/score.h"
#include "../../../atari/src/core/game_file.h"
#include "../../../atari/src/core/lynx_songs.h"
#include "../../../nintendo/src/core/gba/m4a.h"
#include "../../../nintendo/src/core/system.h"
#include "../../../pcengine/src/core/game_file.h"
#include "../../../pcengine/src/core/songs.h"
#include "../../../wonderswan/src/core/game_file.h"
#include "../../../wonderswan/src/core/songs.h"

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
    for (int n = 1; n < 1000; ++n)
        for (const char* ext : {".vgz", ".mp3", ".mid"}) fs::remove(fs::u8path(dir + trf("Canción %02d", n) + ext), ec);
    const std::string stem = fs::u8path(game).stem().u8string();
    auto write = [](const std::string& path, const std::vector<uint8_t>& bytes) {
        std::ofstream out(fs::u8path(path), std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return static_cast<bool>(out);
    };
    plumneo::NeoGeoScores scores;
    int saved = 0;
    for (size_t i = 0; i < songs.size(); ++i) {
        if (progress && progress->cancel) break;
        const std::string title = trf("Canción %02d", static_cast<int>(i + 1));
        if (write(dir + title + ".vgz", songs[i].vgz)) ++saved;
        // And as the console plays it, an MP3; and its score, a MIDI.
        write(dir + title + ".mp3",
              plum::encodeMp3(plumneo::SongRipper::render(songs[i]), 44100, 192, {title, stem, "", static_cast<int>(i + 1)}));
        if (scores.add(songs[i].vgz)) write(dir + title + ".mid", scores.midi(scores.songs() - 1, title));
    }
    // The instruments the MIDIs play with.
    if (scores.songs()) write(dir + "Instrumentos.sf2", scores.soundFont(stem));
    return saved;
}

int ripGbaSongs(const std::string& soundFolder, const std::string& game, SongProgress* progress, std::string* error) {
    std::vector<uint8_t> rom;
    std::string name;
    if (!plumnin::readRomFile(game, rom, &name, error)) return 0;
    std::vector<plumnin::m4a::Song> songs;
    if (!plumnin::m4a::findSongs(rom, &songs, error)) return 0;
    if (progress) progress->steps = static_cast<int>(songs.size()) + 1;
    const std::string stem = fs::u8path(game).stem().u8string();
    const std::string dir = soundFolder + "tracks/" + stem + "/";
    std::error_code ec;
    fs::create_directories(fs::u8path(dir), ec);
    auto write = [](const std::string& path, const std::vector<uint8_t>& bytes) {
        std::ofstream out(fs::u8path(path), std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return static_cast<bool>(out);
    };
    // Those of an earlier time go: the ones found now replace them.
    for (int n = 1; n < 1000; ++n)
        for (const char* ext : {".mid", ".mp3"}) fs::remove(fs::u8path(dir + trf("Canción %02d", n) + ext), ec);
    write(dir + tr("Instrumentos") + ".sf2", plumnin::m4a::soundFont(rom, songs, stem));
    const std::vector<uint32_t> groups = plumnin::m4a::voiceGroups(songs);
    int saved = 0;
    for (size_t i = 0; i < songs.size(); ++i) {
        if (progress) {
            if (progress->cancel) return -1;
            progress->step = static_cast<int>(i) + 1;
        }
        const plumnin::m4a::Song& s = songs[i];
        const std::string title = trf("Canción %02d", static_cast<int>(i + 1));
        const int bank = static_cast<int>(std::find(groups.begin(), groups.end(), s.voiceGroup) - groups.begin());
        if (!write(dir + title + ".mid", plumnin::m4a::songMidi(rom, s, bank, title))) continue;
        std::vector<int16_t> pcm;
        const std::atomic<bool>* cancel = progress ? &progress->cancel : nullptr;
        if (!plumnin::m4a::renderSong(rom, s, {}, &pcm, cancel)) return -1;
        write(dir + title + ".mp3", plum::encodeMp3(pcm, 44100, 192, {title, stem, "", static_cast<int>(i + 1)}));
        ++saved;
        if (progress) progress->found = saved;
    }
    return saved;
}

namespace {

// A hunt for the songs of a game whose music plays from an interrupt (core/song_hunt.h):
// `run` reads the game and hunts, `render` plays a song for its MP3. Each song as a .vgz and
// an MP3 in tracks/<game>/.
using HuntSong = plum::SongHunt::Song;
int ripHuntSongs(const std::string& soundFolder, const std::string& game,
                 const std::function<bool(const plum::SongHunt::Options&, plum::SongHunt::Progress*, std::vector<HuntSong>*,
                                          std::string*)>& run,
                 const std::function<std::vector<int16_t>(const HuntSong&)>& render, SongProgress* progress,
                 std::string* error) {
    const std::string stem = fs::u8path(game).stem().u8string();
    plum::SongHunt::Options options;
    options.game = stem;
    // Its own progress, mirrored into `progress` while it runs on a thread of its own.
    plum::SongHunt::Progress own;
    std::vector<HuntSong> songs;
    std::atomic<bool> done{false};
    bool ok = false;
    std::thread rip([&] {
        ok = run(options, &own, &songs, error);
        done = true;
    });
    while (!done) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (!progress) continue;
        if (progress->cancel) own.cancel = true;
        progress->steps = own.steps.load() + 1;
        progress->step = own.step.load();
        progress->found = own.found.load();
    }
    rip.join();
    if (own.cancel) return -1;
    if (!ok) return 0;
    const std::string dir = soundFolder + "tracks/" + stem + "/";
    std::error_code ec;
    fs::create_directories(fs::u8path(dir), ec);
    // Those of an earlier time go: the ones found now replace them.
    for (int n = 1; n < 1000; ++n)
        for (const char* ext : {".vgz", ".mp3"}) fs::remove(fs::u8path(dir + trf("Canción %02d", n) + ext), ec);
    auto write = [](const std::string& path, const std::vector<uint8_t>& bytes) {
        std::ofstream out(fs::u8path(path), std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return static_cast<bool>(out);
    };
    int saved = 0;
    for (size_t i = 0; i < songs.size(); ++i) {
        if (progress && progress->cancel) return -1;
        const std::string title = trf("Canción %02d", static_cast<int>(i + 1));
        if (!write(dir + title + ".vgz", songs[i].vgz)) continue;
        write(dir + title + ".mp3", plum::encodeMp3(render(songs[i]), 44100, 192, {title, stem, "", static_cast<int>(i + 1)}));
        ++saved;
    }
    if (progress) progress->step = progress->steps.load();
    return saved;
}

}  // namespace

int ripPceSongs(const std::string& soundFolder, const std::string& game, SongProgress* progress, std::string* error) {
    std::vector<uint8_t> rom;
    if (!plumpce::readGameFile(game, rom, error)) return 0;
    return ripHuntSongs(
        soundFolder, game,
        [&rom](const plum::SongHunt::Options& o, plum::SongHunt::Progress* p, std::vector<HuntSong>* songs, std::string* e) {
            return plumpce::SongRipper::run(rom, o, p, songs, e);
        },
        [](const HuntSong& s) { return plumpce::SongRipper::render(s); }, progress, error);
}

int ripWonderSwanSongs(const std::string& soundFolder, const std::string& game, SongProgress* progress, std::string* error) {
    std::vector<uint8_t> rom;
    if (!plumws::readGameFile(game, rom, error)) return 0;
    return ripHuntSongs(
        soundFolder, game,
        [&rom](const plum::SongHunt::Options& o, plum::SongHunt::Progress* p, std::vector<HuntSong>* songs, std::string* e) {
            return plumws::SongRipper::run(rom, o, p, songs, e);
        },
        [](const HuntSong& s) { return plumws::SongRipper::render(s); }, progress, error);
}

int ripLynxSongs(const std::string& soundFolder, const std::string& game, const std::string& boot, SongProgress* progress,
                 std::string* error) {
    std::vector<uint8_t> rom, bios;
    if (!plumatari::readGameFile(game, rom, error)) return 0;
    if (!boot.empty()) {
        std::ifstream in(fs::u8path(boot), std::ios::binary);
        bios.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    return ripHuntSongs(
        soundFolder, game,
        [&rom, &bios](const plum::SongHunt::Options& o, plum::SongHunt::Progress* p, std::vector<HuntSong>* songs, std::string* e) {
            return plumatari::LynxSongRipper::run(rom, bios, o, p, songs, e);
        },
        [](const HuntSong& s) { return plumatari::LynxSongRipper::render(s); }, progress, error);
}

NeoGeoSongJob::~NeoGeoSongJob() { stop(); }

void NeoGeoSongJob::start(const std::string& soundFolder, const std::string& game, const std::string& bios,
                          plumneo::BiosKind kind) {
    start(game, [soundFolder, game, bios, kind](SongProgress* progress, std::string* error) {
        return ripNeoGeoSongs(soundFolder, game, bios, kind, progress, error);
    });
}

void NeoGeoSongJob::start(const std::string& game, std::function<int(SongProgress*, std::string*)> rip) {
    stop();
    progress_ = std::make_unique<plumneo::SongRipper::Progress>();
    done_ = false;
    saved_ = 0;
    error_.clear();
    game_ = game;
    thread_ = std::thread([this, rip = std::move(rip)] {
        saved_ = rip(progress_.get(), &error_);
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
