// plumemu-headless with a Neo Geo Pocket cartridge: the shared runner (common/src/headless)
// around the Neo Geo Pocket. Run it with --help for the options.
#include "headless.h"

#include <cstdio>
#include <string>
#include <vector>

#include "../core/game_file.h"
#include "../core/ngpocket.h"
#include "headless/headless_run.h"
#include "headless/headless_tools.h"

namespace plumngp {

using namespace plum::headless;

namespace {

const char* kUsage = R"(usage: plumemu-headless <game.ngp|game.ngc> [options]

  game                  a cartridge (.ngp, .ngc or .npc, or inside a .zip)

Running
  --frames N            frames to run (default 600); frames are numbered from 0
  --ngp-mono            on a black and white Neo Geo Pocket (a .ngp runs on one already)
  --ngp-color           on a Neo Geo Pocket Color (a .ngc runs on one already)
  --japanese            the console set to Japanese (else English)
  --load-state FILE     start from this savestate (after loading the game)

Input
  --input FILE          input script (the buttons: up down left right a b, start for Option)
  --do "LINE"           one script line given on the command line (can repeat)

Netplay, output and checks as for the other consoles: --netplay-host, --netplay-join,
--png, --layers, --map, --png-every, --out-dir, --wav, --gif, --avi, --save-state, --dump-ram,
--hash-log, --json, --quiet, --expect-hash, --expect-audio, --expect-log, --cheat (4A2B:09).
)";

class NgpGame : public RunGame {
public:
    NeoGeoPocket ngp;

    plum::ConsoleBase& console() override { return ngp; }
    const std::vector<int16_t>& samples() override { return ngp.audioSamples(); }
    bool writeRam(const std::string& path) override { return writeFile(path, ngp.ram(), NeoGeoPocket::kRamSize); }
    std::string title() override { return ngp.info().name; }
    std::string system() override { return ngp.color() ? kColorSystemKey : kSystemKey; }
    bool pal() override { return false; }
};

}  // namespace

int headlessMain(int argc, char** argv) {
    RunOptions o;
    int color = -1;
    bool japanese = false;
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
        } else if (a == "--ngp-mono") color = 0;
        else if (a == "--ngp-color") color = 1;
        else if (a == "--japanese") japanese = true;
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

    NgpGame run;
    NeoGeoPocket& ngp = run.ngp;
    std::vector<uint8_t> rom;
    std::string error;
    if (!readGameFile(o.game, rom, &error)) {
        std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.c_str());
        return 1;
    }
    // A .ngp on the black and white one, unless its header says it is made for the Color.
    ngp.setColor(color >= 0 ? color == 1 : isColorGame(o.game) || readCartridgeInfo(rom).color);
    if (!ngp.loadRom(std::move(rom), &error)) {
        std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.c_str());
        return 1;
    }
    if (japanese) {
        ngp.setJapanese(true);
        ngp.reset();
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
    ngp.setCheats(cheats);
    if (!o.stateIn.empty() && !loadStateFile(ngp, o.stateIn)) return 1;
    ngp.setSampleRate(44100);
    ngp.clearAudio();
    return plum::headless::run(run, o);
}

}  // namespace plumngp
