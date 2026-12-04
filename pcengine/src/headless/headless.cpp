// plumemu-headless with a PC Engine HuCard or CD: the shared runner (common/src/headless) around
// the PC Engine. Run it with --help for the options.
#include "headless.h"

#include <cstdio>
#include <string>
#include <vector>

#include "../core/game_file.h"
#include "../core/level_reader.h"
#include "../core/pc_engine.h"
#include "../core/songs.h"
#include "headless/headless_run.h"
#include "headless/headless_tools.h"

namespace plumpce {

using namespace plum::headless;

namespace {

const char* kUsage = R"(usage: plumemu-headless <game.pce|game.cue|game.chd> [options]

  game                  a HuCard (.pce, or inside a .zip), or a PC Engine CD disc (.cue
                        or .chd), which needs --system-card
  --system-card FILE    the System Card (a .pce) that a disc boots from

Running
  --frames N            frames to run (default 600); frames are numbered from 0
  --turbografx          a TurboGrafx-16 (the games read the region from the pad port);
                        a Japanese PC Engine without it
  --multitap            the five-player adapter (needed for the second pad)
  --no-pad2             nothing on the second pad
  --load-state FILE     start from this savestate (after loading the game)
  --read-level PREFIX   the level being played after the last frame, read from the game
                        (Neutopia II's overworld): PREFIX_level.png
  --rip-songs DIR       Sacar canciones: every song of the HuCard, each to DIR as a .vgz
                        with its loop and as an .mp3 (twice round it, faded out), then exit

Input
  --input FILE          input script (the buttons: up down left right a (I) b (II)
                        select start (Run); p2.* for the second pad)
  --do "LINE"           one script line given on the command line (can repeat)

Netplay, output and checks as for the other consoles: --netplay-host, --netplay-join,
--png, --layers, --map, --png-every, --out-dir, --wav, --gif, --avi, --save-state, --dump-ram,
--hash-log, --json, --quiet, --expect-hash, --expect-audio, --expect-log.
)";

class PceGame : public RunGame {
public:
    PcEngine pce;

    plum::ConsoleBase& console() override { return pce; }
    const std::vector<int16_t>& samples() override { return pce.audioSamples(); }
    bool writeRam(const std::string& path) override { return writeFile(path, pce.ram(), PcEngine::kRamSize); }
    std::string title() override { return {}; }
    std::string system() override { return pce.cdMode() ? kCdSystemKey : kSystemKey; }
    bool pal() override { return false; }
    std::string readLevelOut;
    bool writeOutputs() override {
        if (readLevelOut.empty()) return true;
        // --read-level: the level being played, read from the game (Neutopia II).
        bool ok = true;
        std::vector<plum::LevelMap::Scene> scenes;
        if (!readLevel(pce, scenes)) {
            std::fprintf(stderr, "no level to read (%s)\n", levelReaderFor(pce).empty() ? "the game has no level reader" : "not in a level now");
            ok = false;
        }
        for (const plum::LevelMap::Scene& s : scenes) {
            std::vector<uint8_t> png;
            const std::string path = readLevelOut + "_level.png";
            if (!plum::LevelMap::encodePng(s, plum::LevelMap::Look{}, png) || !writeFile(path, png.data(), png.size())) ok = false;
            else std::printf("level %s: %dx%d\n", s.name.c_str(), s.width, s.height);
        }
        LevelCamera camera;
        if (readCamera(pce, camera))
            std::printf("camera %s: %d,%d %dx%d\n", camera.level.c_str(), camera.x, camera.y, camera.width, camera.height);
        return ok;
    }
};

}  // namespace

int headlessMain(int argc, char** argv) {
    RunOptions o;
    bool turbografx = false, multitap = false;
    std::string systemCard, ripDir, readLevelOut;
    if (argc < 2) {
        std::fputs(kUsage, stderr);
        return 2;
    }
    for (Args args(argc, argv); args.next();) {
        const std::string& a = args.arg();
        if (a == "--help" || a == "-h") {
            std::fputs(kUsage, stdout);
            return 0;
        } else if (o.parse(args)) {
        } else if (a == "--turbografx") turbografx = true;
        else if (a == "--multitap") multitap = true;
        else if (a == "--system-card") systemCard = args.value();
        else if (a == "--rip-songs") ripDir = args.value();
        else if (a == "--read-level") readLevelOut = args.value();
        else if (a.size() > 2 && a.compare(0, 2, "--") == 0) {
            std::fprintf(stderr, "unknown option %s (see --help)\n", a.c_str());
            return 2;
        } else if (!o.game.empty()) {
            std::fprintf(stderr, "only one game at a time (%s and %s)\n", o.game.c_str(), a.c_str());
            return 2;
        } else o.game = a;
        if (args.missing()) {
            std::fprintf(stderr, "%s needs a valid value (see --help)\n", a.c_str());
            return 2;
        }
    }
    if (o.game.empty()) {
        std::fputs(kUsage, stderr);
        return 2;
    }
    if (const int code = o.loadInput(); code >= 0) return code;

    if (!ripDir.empty()) {
        std::vector<uint8_t> rom;
        std::string error;
        if (isCdGame(o.game) || !readGameFile(o.game, rom, &error)) {
            std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.empty() ? "a disc's music is CD audio" : error.c_str());
            return 1;
        }
        return ripHuntedSongs(
            o.game, ripDir, o.quiet,
            [&rom](const SongRipper::Options& options, std::vector<SongRipper::Song>* songs, std::string* e, std::string* report) {
                return SongRipper::run(rom, options, nullptr, songs, e, report);
            },
            [](const SongRipper::Song& s) { return SongRipper::render(s); });
    }

    PceGame run;
    run.readLevelOut = readLevelOut;
    std::vector<uint8_t> rom;
    std::string error;
    if (isCdGame(o.game) ? !openCdGame(run.pce, o.game, systemCard, &error)
                         : !readGameFile(o.game, rom, &error) || !run.pce.loadRom(std::move(rom), &error)) {
        std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.c_str());
        return 1;
    }
    PcEngine& pce = run.pce;
    pce.setJapanese(!turbografx && !pce.turboGrafxCard());
    pce.setMultitap(multitap || (o.netplay() && !o.noPad2));
    if (!o.cheats.empty()) {
        std::fprintf(stderr, "--cheat: the PC Engine has no cheat codes yet\n");
        return 2;
    }
    if (!o.stateIn.empty() && !loadStateFile(pce, o.stateIn)) return 1;
    pce.setSampleRate(44100);
    pce.clearAudio();
    return plum::headless::run(run, o);
}

}  // namespace plumpce
