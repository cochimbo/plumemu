// plumemu-headless with a Vectrex cartridge: the shared runner (common/src/headless)
// around the Vectrex. Run it with --help for the options.
#include "headless.h"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "../core/vectrex.h"
#include "../core/game_file.h"
#include "headless/headless_run.h"
#include "headless/headless_tools.h"

namespace plumvec {

using namespace plum::headless;

namespace {

const char* kUsage = R"(usage: plumemu-headless <game.vec> [options]

  game                  a cartridge (.vec or .gam, a .bin that starts as one, or inside a .zip)

Running
  --frames N            frames to run (default 600); frames are numbered from 0
  --bios FILE           the Vectrex's BIOS (8 KB); without it, vectrex.bin beside the game
  --load-state FILE     start from this savestate (after loading the game)

Input
  --input FILE          input script (the buttons: up down left right for the stick, and
                        y x b a for buttons 1 to 4)
  --do "LINE"           one script line given on the command line (can repeat)

Netplay, output and checks as for the other consoles: --netplay-host, --netplay-join,
--png, --layers, --map, --png-every, --out-dir, --wav, --gif, --avi, --save-state, --dump-ram,
--hash-log, --json, --quiet, --expect-hash, --expect-audio, --expect-log, --cheat (C880:09).
)";

class VecGame : public RunGame {
public:
    Vectrex vx;

    plum::ConsoleBase& console() override { return vx; }
    const std::vector<int16_t>& samples() override { return vx.audioSamples(); }
    bool writeRam(const std::string& path) override { return writeFile(path, vx.ram(), Vectrex::kRamSize); }
    std::string title() override { return vx.title(); }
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

    VecGame run;
    Vectrex& vx = run.vx;
    std::string error;
    if (biosPath.empty()) {
        const std::filesystem::path beside = std::filesystem::u8path(o.game).parent_path() / "vectrex.bin";
        std::error_code ec;
        if (std::filesystem::exists(beside, ec)) biosPath = beside.u8string();
    }
    if (biosPath.empty()) {
        std::fputs("the Vectrex needs its BIOS: --bios FILE, or vectrex.bin beside the game\n", stderr);
        return 1;
    }
    {
        std::vector<uint8_t> bios;
        if (!readFile(biosPath, bios) || !vx.setBios(std::move(bios), &error)) {
            std::fprintf(stderr, "cannot load the BIOS %s: %s\n", biosPath.c_str(), error.empty() ? "cannot read it" : error.c_str());
            return 1;
        }
    }
    std::vector<uint8_t> rom;
    if (!readGameFile(o.game, rom, &error) || !vx.loadRom(std::move(rom), &error)) {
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
    vx.setCheats(cheats);
    if (!o.stateIn.empty() && !loadStateFile(vx, o.stateIn)) return 1;
    vx.setSampleRate(44100);
    vx.clearAudio();
    return plum::headless::run(run, o);
}

}  // namespace plumvec
