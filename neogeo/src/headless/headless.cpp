// plumemu-headless with a Neo Geo game: the shared runner (common/src/headless) around the
// console. Run it with --help for the options.
#include "headless.h"

#include <cstdio>
#include <string>
#include <vector>

#include "../core/game_file.h"
#include "../core/neogeo.h"
#include "headless/headless_run.h"
#include "headless/headless_tools.h"

namespace plumneo {

using namespace plum::headless;

namespace {

const char* kUsage = R"(usage: plumemu-headless <game.zip> [options]

  game                  a Neo Geo set as MAME keeps it (mslug.zip)
  --bios FILE           the BIOS set (neogeo.zip; by default the one beside the game or
                        one folder up)
  --aes                 a home console, with its BIOS (the default)
  --mvs                 an arcade board, with its BIOS: Select puts in a coin
  --unibios             the Universe BIOS, if the BIOS set has it

Running
  --frames N            frames to run (default 600); frames are numbered from 0
  --load-state FILE     start from this savestate (after loading the game)

Input
  --input FILE          input script (the buttons: up down left right, b a y x (the
                        Neo Geo's A B C D), start, select; p2.* for the second joystick)
  --do "LINE"           one script line given on the command line (can repeat)

Netplay, output and checks as for the other consoles: --netplay-host, --netplay-join,
--png, --layers, --png-every, --out-dir, --wav, --gif, --avi, --save-state, --dump-ram,
--hash-log, --json, --quiet, --expect-hash, --expect-audio, --expect-log, --cheat.
)";

class NeoGame : public RunGame {
public:
    NeoGeo ng;

    plum::ConsoleBase& console() override { return ng; }
    const std::vector<int16_t>& samples() override { return ng.audioSamples(); }
    bool writeRam(const std::string& path) override { return writeFile(path, ng.ram(), NeoGeo::kRamSize); }
    std::string title() override { return ng.title(); }
    std::string system() override { return kSystemKey; }
    bool pal() override { return false; }
};

}  // namespace

int headlessMain(int argc, char** argv) {
    RunOptions o;
    std::string biosPath;
    BiosKind kind = BiosKind::Aes;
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
        } else if (a == "--bios") {
            biosPath = args.value();
        } else if (a == "--aes") {
            kind = BiosKind::Aes;
        } else if (a == "--mvs") {
            kind = BiosKind::Mvs;
        } else if (a == "--unibios") {
            kind = BiosKind::Unibios;
        } else if (a.size() > 2 && a.compare(0, 2, "--") == 0) {
            std::fprintf(stderr, "unknown option %s (see --help)\n", a.c_str());
            return 2;
        } else if (!o.game.empty()) {
            std::fprintf(stderr, "only one game at a time (%s and %s)\n", o.game.c_str(), a.c_str());
            return 2;
        } else {
            o.game = a;
        }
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

    NeoGame run;
    std::string error;
    if (biosPath.empty()) biosPath = findBiosBeside(o.game);
    if (biosPath.empty()) {
        std::fprintf(stderr, "cannot load %s: no Neo Geo BIOS (neogeo.zip) beside it; give one with --bios\n", o.game.c_str());
        return 1;
    }
    Bios bios;
    if (!readBios(biosPath, kind, bios, &error)) {
        std::fprintf(stderr, "--bios %s: %s\n", biosPath.c_str(), error.c_str());
        return 1;
    }
    run.ng.setBios(std::move(bios));
    RomSet set;
    if (!readRomSet(o.game, set, &error) || !run.ng.loadGame(std::move(set), &error)) {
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
    run.ng.setCheats(cheats);
    if (!o.stateIn.empty() && !loadStateFile(run.ng, o.stateIn)) return 1;
    run.ng.setSampleRate(44100);
    run.ng.clearAudio();
    return plum::headless::run(run, o);
}

}  // namespace plumneo
