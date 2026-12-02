// plumemu-headless with a Virtual Boy cartridge: the shared runner (common/src/headless)
// around the Virtual Boy. Run it with --help for the options.
#include "headless.h"

#include <cstdio>
#include <string>
#include <vector>

#include "../core/game_file.h"
#include "../core/virtualboy.h"
#include "headless/headless_run.h"
#include "headless/headless_tools.h"

namespace plumvb {

using namespace plum::headless;

namespace {

const char* kUsage = R"(usage: plumemu-headless <game.vb> [options]

  game                  a cartridge (.vb, or inside a .zip)

Running
  --frames N            frames to run (default 600, 50 a second); frames are numbered from 0
  --stereo MODE         how the two eyes are shown: anaglyph (red and cyan, the default),
                        left or right (one eye, red)
  --load-state FILE     start from this savestate (after loading the game)

Input
  --input FILE          input script (the buttons: up down left right the left cross, a b l r
                        start select; the second pad's cross is the right one)
  --do "LINE"           one script line given on the command line (can repeat)

Netplay, output and checks as for the other consoles: --netplay-host, --netplay-join,
--png, --png-every, --out-dir, --wav, --gif, --avi, --save-state, --dump-ram, --hash-log,
--json, --quiet, --expect-hash, --expect-audio, --expect-log, --cheat (1A2B:09).
)";

class VbGame : public RunGame {
public:
    VirtualBoy vb;

    plum::ConsoleBase& console() override { return vb; }
    const std::vector<int16_t>& samples() override { return vb.audioSamples(); }
    bool writeRam(const std::string& path) override { return writeFile(path, vb.ram(), VirtualBoy::kRamSize); }
    std::string title() override { return vb.title(); }
    std::string system() override { return kSystemKey; }
    bool pal() override { return false; }
};

}  // namespace

int headlessMain(int argc, char** argv) {
    RunOptions o;
    Stereo stereo = Stereo::Anaglyph;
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
        } else if (a == "--stereo") {
            const std::string v = args.value();
            if (v == "anaglyph") stereo = Stereo::Anaglyph;
            else if (v == "left") stereo = Stereo::LeftEye;
            else if (v == "right") stereo = Stereo::RightEye;
            else args.setMissing();
        } else if (a.size() > 2 && a.compare(0, 2, "--") == 0) {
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

    VbGame run;
    VirtualBoy& vb = run.vb;
    std::string error;
    std::vector<uint8_t> rom;
    if (!readGameFile(o.game, rom, &error) || !vb.loadRom(std::move(rom), &error)) {
        std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.c_str());
        return 1;
    }
    vb.setStereo(stereo);
    std::vector<plum::CheatPatch> cheats;
    for (const std::string& code : o.cheats) {
        plum::CheatPatch p;
        if (!decodeCheat(code, &p, &error)) {
            std::fprintf(stderr, "--cheat %s: %s\n", code.c_str(), error.c_str());
            return 2;
        }
        cheats.push_back(p);
    }
    vb.setCheats(cheats);
    if (!o.stateIn.empty() && !loadStateFile(vb, o.stateIn)) return 1;
    vb.setSampleRate(44100);
    vb.clearAudio();
    return plum::headless::run(run, o);
}

}  // namespace plumvb
