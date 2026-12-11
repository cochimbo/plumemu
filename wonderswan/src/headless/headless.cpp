// plumemu-headless with a WonderSwan cartridge: the shared runner (common/src/headless)
// around the WonderSwan. Run it with --help for the options.
#include "headless.h"

#include <cstdio>
#include <string>
#include <vector>

#include "../core/game_file.h"
#include "../core/level_reader.h"
#include "../core/songs.h"
#include "../core/wonderswan.h"
#include "headless/headless_run.h"
#include "headless/headless_tools.h"

namespace plumws {

using namespace plum::headless;

namespace {

const char* kUsage = R"(usage: plumemu-headless <game.ws|game.wsc> [options]

  game                  a cartridge (.ws or .wsc, or inside a .zip)

Running
  --frames N            frames to run (default 600); frames are numbered from 0
  --mono                on a WonderSwan (a .ws runs on one already)
  --color               on a WonderSwan Color (a .wsc runs on one already)
  --load-state FILE     start from this savestate (after loading the game)
  --read-level PREFIX   the area being played (Final Fantasy), read from the game at the end, to
                        PREFIX_level.png
  --rip-songs DIR       Sacar canciones: every song of the cartridge, each to DIR as a .vgz
                        with its loop and as an .mp3 (twice round it, faded out), then exit

Input
  --input FILE          input script (the buttons: up down left right (the X cross),
                        x r y l (the Y cross: up, right, down, left), a b start)
  --do "LINE"           one script line given on the command line (can repeat)

Netplay, output and checks as for the other consoles: --netplay-host, --netplay-join,
--png, --layers, --map, --png-every, --out-dir, --wav, --gif, --avi, --save-state, --dump-ram,
--hash-log, --json, --quiet, --expect-hash, --expect-audio, --expect-log.
)";

class WsGame : public RunGame {
public:
    WonderSwan ws;

    plum::ConsoleBase& console() override { return ws; }
    const std::vector<int16_t>& samples() override { return ws.audioSamples(); }
    bool writeRam(const std::string& path) override { return writeFile(path, ws.ram(), ws.color() ? WonderSwan::kRamSize : 0x4000); }
    std::string title() override { return {}; }
    std::string system() override { return ws.color() ? kColorSystemKey : kSystemKey; }
    bool pal() override { return false; }
    std::string readLevelOut;
    bool writeOutputs() override {
        if (readLevelOut.empty()) return true;
        // --read-level: the area being played, read from the game.
        bool ok = true;
        std::vector<plum::LevelMap::Scene> scenes;
        if (!readLevel(ws, scenes)) {
            std::fprintf(stderr, "no level to read (%s)\n", levelReaderFor(ws).empty() ? "the game has no level reader" : "not in a level now");
            ok = false;
        }
        for (const plum::LevelMap::Scene& s : scenes) {
            std::vector<uint8_t> png;
            const std::string path = readLevelOut + "_level.png";
            if (!plum::LevelMap::encodePng(s, plum::LevelMap::Look{}, png) || !writeFile(path, png.data(), png.size())) ok = false;
            else std::printf("level %s: %dx%d\n", s.name.c_str(), s.width, s.height);
        }
        LevelCamera camera;
        if (readCamera(ws, camera))
            std::printf("camera %s: %d,%d %dx%d\n", camera.level.c_str(), camera.x, camera.y, camera.width, camera.height);
        return ok;
    }
};

}  // namespace

int headlessMain(int argc, char** argv) {
    RunOptions o;
    int color = -1;
    std::string ripDir, readLevelOut;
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
        } else if (a == "--mono") color = 0;
        else if (a == "--color") color = 1;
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
        if (!readGameFile(o.game, rom, &error)) {
            std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.c_str());
            return 1;
        }
        return ripHuntedSongs(
            o.game, ripDir, o.quiet,
            [&rom](const SongRipper::Options& options, std::vector<SongRipper::Song>* songs, std::string* e, std::string* report) {
                return SongRipper::run(rom, options, nullptr, songs, e, report);
            },
            [](const SongRipper::Song& s) { return SongRipper::render(s); });
    }

    WsGame run;
    run.readLevelOut = readLevelOut;
    WonderSwan& ws = run.ws;
    ws.setColor(color >= 0 ? color == 1 : isColorGame(o.game));
    std::vector<uint8_t> rom;
    std::string error;
    if (!readGameFile(o.game, rom, &error) || !ws.loadRom(std::move(rom), &error)) {
        std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.c_str());
        return 1;
    }
    if (!o.cheats.empty()) {
        std::fprintf(stderr, "--cheat: the WonderSwan has no cheat codes yet\n");
        return 2;
    }
    if (!o.stateIn.empty() && !loadStateFile(ws, o.stateIn)) return 1;
    ws.setSampleRate(44100);
    ws.clearAudio();
    return plum::headless::run(run, o);
}

}  // namespace plumws
