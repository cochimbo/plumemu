// plumemu-headless with an Atari 2600, 5200, 7800 or Lynx cartridge: the shared runner
// (common/src/headless) around the console. Run it with --help for the options.
#include "headless.h"

#include <cstdio>
#include <string>
#include <vector>

#include "../core/game_file.h"
#include "../core/atari2600.h"
#include "../core/atari7800.h"
#include "../core/atari5200.h"
#include "../core/lynx.h"
#include "../core/lynx_songs.h"
#include "headless/headless_run.h"
#include "headless/headless_tools.h"

namespace plumatari {

using namespace plum::headless;

namespace {

const char* kUsage = R"(usage: plumemu-headless <game.a26|game.a78|game.a52|game.lnx> [options]

  game                  a 2600 cartridge (.a26), a 7800 one (.a78), a 5200 one (.a52, or
                        a .bin) or a Lynx one (.lnx, .lyx; or a BLL program), or inside a .zip
  --bios FILE           the Lynx's boot ROM (lynxboot.img, 512 bytes): its cartridges
                        need it, BLL programs do not; or the 5200's BIOS (5200.rom, 2 KB),
                        without which plumemu's own runs

Running
  --frames N            frames to run (default 600); frames are numbered from 0
  --load-state FILE     start from this savestate (after loading the game)
  --rip-songs DIR       Sacar canciones, with a Lynx game: every song of it, each to DIR as
                        a .vgz with its loop and as an .mp3 (twice round it, faded out),
                        then exit

Input
  --input FILE          input script (the buttons: up down left right a (fire; the
                        7800's right button) b (the 7800's left one), start (the Reset
                        switch), select, x (the 7800's Pause); l and r flip the
                        difficulty switches; p2.* for the second joystick; on the
                        Lynx a and b are its buttons, l and r Option 1 and 2, start
                        Pause; on the 5200 a and b are the top and bottom fire buttons,
                        the cross the stick, start Start, select Pause, y 1, x 2, l * and
                        r #)
  --do "LINE"           one script line given on the command line (can repeat)

Netplay, output and checks as for the other consoles: --netplay-host, --netplay-join,
--png, --layers, --map, --png-every, --out-dir, --wav, --gif, --avi, --save-state, --dump-ram,
--hash-log, --json, --quiet, --expect-hash, --expect-audio, --expect-log.
)";

class AtariGame : public RunGame {
public:
    Atari2600 vcs;

    plum::ConsoleBase& console() override { return vcs; }
    const std::vector<int16_t>& samples() override { return vcs.audioSamples(); }
    bool writeRam(const std::string& path) override { return writeFile(path, vcs.ram(), Atari2600::kRamSize); }
    std::string title() override { return {}; }
    std::string system() override { return kSystemKey; }
    bool pal() override { return vcs.pal(); }
};

class Atari7800Game : public RunGame {
public:
    Atari7800 a;

    plum::ConsoleBase& console() override { return a; }
    const std::vector<int16_t>& samples() override { return a.audioSamples(); }
    bool writeRam(const std::string& path) override { return writeFile(path, a.ram(), Atari7800::kRamSize); }
    std::string title() override { return a.cartridge().title(); }
    std::string system() override { return k7800SystemKey; }
    bool pal() override { return a.pal(); }
};

class Atari5200Game : public RunGame {
public:
    Atari5200 a;

    plum::ConsoleBase& console() override { return a; }
    const std::vector<int16_t>& samples() override { return a.audioSamples(); }
    bool writeRam(const std::string& path) override { return writeFile(path, a.ram(), Atari5200::kRamSize); }
    std::string title() override { return a.title(); }
    std::string system() override { return k5200SystemKey; }
    bool pal() override { return false; }
};

class LynxGame : public RunGame {
public:
    Lynx l;

    plum::ConsoleBase& console() override { return l; }
    const std::vector<int16_t>& samples() override { return l.audioSamples(); }
    bool writeRam(const std::string& path) override { return writeFile(path, l.ram(), 0x10000); }
    std::string title() override { return l.title(); }
    std::string system() override { return kLynxSystemKey; }
    bool pal() override { return false; }
};

}  // namespace

int headlessMain(int argc, char** argv) {
    RunOptions o;
    std::string bios, ripDir;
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
            bios = args.value();
        } else if (a == "--rip-songs") {
            ripDir = args.value();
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

    std::vector<uint8_t> rom;
    std::string error;
    if (!readGameFile(o.game, rom, &error)) {
        std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.c_str());
        return 1;
    }
    const bool is7800 = is7800Game(o.game), lynx = isLynxGame(o.game), is5200 = !is7800 && !lynx && is5200Game(o.game);
    std::vector<plum::CheatPatch> cheats;
    for (const std::string& code : o.cheats) {
        plum::CheatPatch p;
        if (!(lynx     ? decodeCheatLynx(code, &p, &error)
               : is7800 ? decodeCheat7800(code, &p, &error)
               : is5200 ? decodeCheat5200(code, &p, &error)
                        : decodeCheat(code, &p, &error))) {
            std::fprintf(stderr, "--cheat %s: %s\n", code.c_str(), error.c_str());
            return 2;
        }
        cheats.push_back(p);
    }
    auto start = [&](auto& run, auto& console) {
        if (!console.loadRom(std::move(rom), &error)) {
            std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.c_str());
            return 1;
        }
        console.setCheats(cheats);
        if (!o.stateIn.empty() && !loadStateFile(console, o.stateIn)) return 1;
        console.setSampleRate(44100);
        console.clearAudio();
        return plum::headless::run(run, o);
    };
    if (!ripDir.empty()) {
        if (!lynx) {
            std::fprintf(stderr, "--rip-songs: only with a Lynx game\n");
            return 2;
        }
        std::vector<uint8_t> boot;
        std::string why;
        if (!bios.empty() && (!readGameFile(bios, boot, &why) || boot.size() != Lynx::kBiosSize)) {
            std::fprintf(stderr, "--bios %s: not a Lynx boot ROM (512 bytes)\n", bios.c_str());
            return 1;
        }
        return ripHuntedSongs(
            o.game, ripDir, o.quiet,
            [&](const LynxSongRipper::Options& options, std::vector<LynxSongRipper::Song>* songs, std::string* e, std::string* report) {
                return LynxSongRipper::run(rom, boot, options, nullptr, songs, e, report);
            },
            [](const LynxSongRipper::Song& s) { return LynxSongRipper::render(s); });
    }
    if (lynx) {
        LynxGame run;
        if (!bios.empty()) {
            std::vector<uint8_t> boot;
            std::string why;
            if (!readGameFile(bios, boot, &why) || !run.l.setBios(boot)) {
                std::fprintf(stderr, "--bios %s: not a Lynx boot ROM (512 bytes)\n", bios.c_str());
                return 1;
            }
        }
        return start(run, run.l);
    }
    if (is5200) {
        Atari5200Game run;
        if (!bios.empty()) {
            std::vector<uint8_t> data;
            std::string why;
            if (!readGameFile(bios, data, &why) || !run.a.setBios(std::move(data), &why)) {
                std::fprintf(stderr, "--bios %s: not a 5200 BIOS (2 KB)\n", bios.c_str());
                return 1;
            }
        }
        return start(run, run.a);
    }
    if (is7800) {
        Atari7800Game run;
        return start(run, run.a);
    }
    AtariGame run;
    return start(run, run.vcs);
}
}  // namespace plumatari
