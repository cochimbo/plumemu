// plumemu-headless with a ColecoVision cartridge: the shared runner (common/src/headless)
// around the ColecoVision. Run it with --help for the options.
#include "headless.h"

#include <cstdio>
#include <string>
#include <vector>

#include "../core/colecovision.h"
#include "../core/game_file.h"
#include "headless/headless_run.h"
#include "headless/headless_tools.h"

namespace plumcv {

using namespace plum::headless;

namespace {

const char* kUsage = R"(usage: plumemu-headless <game.col> [options]

  game                  a cartridge (.col or .cv, or inside a .zip)

Running
  --frames N            frames to run (default 600); frames are numbered from 0
  --bios FILE           Coleco's BIOS (coleco.rom, 8 KB); without it, the one near the game
                        (coleco.rom, or in a bios folder), else plumemu's few bytes start
                        the cartridge
  --load-state FILE     start from this savestate (after loading the game)

Input
  --input FILE          input script (the buttons: up down left right a b for the two fire
                        buttons; start 1, select 2, y 3, x 4, l * and r # of the keypad)
  --do "LINE"           one script line given on the command line (can repeat)

Netplay, output and checks as for the other consoles: --netplay-host, --netplay-join,
--png, --layers, --map, --png-every, --out-dir, --wav, --gif, --avi, --save-state, --dump-ram,
--hash-log, --json, --quiet, --expect-hash, --expect-audio, --expect-log, --cheat (7010:09).
)";

class CvGame : public RunGame {
public:
    ColecoVision cv;

    plum::ConsoleBase& console() override { return cv; }
    const std::vector<int16_t>& samples() override { return cv.audioSamples(); }
    bool writeRam(const std::string& path) override { return writeFile(path, cv.ram(), ColecoVision::kRamSize); }
    std::string title() override { return cv.title(); }
    std::string system() override { return kSystemKey; }
    bool pal() override { return false; }
};

}  // namespace

int headlessMain(int argc, char** argv) {
    RunOptions o;
    std::string biosPath;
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
        } else if (a == "--bios") biosPath = args.value();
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

    CvGame run;
    ColecoVision& cv = run.cv;
    std::string error;
    if (biosPath.empty()) biosPath = findBiosBeside(o.game);  // coleco.rom or a bios folder near it
    if (!biosPath.empty()) {
        std::vector<uint8_t> bios;
        if (!readFile(biosPath, bios) || !cv.setBios(std::move(bios), &error)) {
            std::fprintf(stderr, "cannot load the BIOS %s: %s\n", biosPath.c_str(), error.empty() ? "cannot read it" : error.c_str());
            return 1;
        }
    }
    std::vector<uint8_t> rom;
    if (!readGameFile(o.game, rom, &error) || !cv.loadRom(std::move(rom), &error)) {
        std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.c_str());
        return 1;
    }
    std::vector<plum::CheatPatch> cheats;
    for (const std::string& code : o.cheats) {
        plum::CheatPatch p;
        if (!decodeCheat(code, &p, &error)) {
            std::fprintf(stderr, "--cheat %s: %s\n", code.c_str(), error.c_str());
            return 2;
        }
        cheats.push_back(p);
    }
    cv.setCheats(cheats);
    if (!o.stateIn.empty() && !loadStateFile(cv, o.stateIn)) return 1;
    cv.setSampleRate(44100);
    cv.clearAudio();
    return plum::headless::run(run, o);
}

}  // namespace plumcv
