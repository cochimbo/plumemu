// plumemu-headless with a PC Engine HuCard or CD: the shared runner (common/src/headless) around
// the PC Engine. Run it with --help for the options.
#include "headless.h"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "../core/game_file.h"
#include "../core/pc_engine.h"
#include "../core/songs.h"
#include "core/mp3_encode.h"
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
};

}  // namespace

int headlessMain(int argc, char** argv) {
    RunOptions o;
    bool turbografx = false, multitap = false;
    std::string systemCard, ripDir;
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
        std::string error, report;
        if (isCdGame(o.game) || !readGameFile(o.game, rom, &error)) {
            std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.empty() ? "a disc's music is CD audio" : error.c_str());
            return 1;
        }
        SongRipper::Options options;
        options.game = std::filesystem::u8path(o.game).stem().u8string();
        std::vector<SongRipper::Song> songs;
        const bool ok = SongRipper::run(rom, options, nullptr, &songs, &error, &report);
        if (!o.quiet) std::fputs(report.c_str(), stdout);
        if (!ok) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        std::filesystem::create_directories(std::filesystem::u8path(ripDir));
        for (const SongRipper::Song& s : songs) {
            char file[64];
            std::snprintf(file, sizeof file, "/song %03d", s.number);
            const std::vector<int16_t> pcm = SongRipper::render(s);
            const std::vector<uint8_t> mp3 = plum::encodeMp3(pcm, 44100, 192, {file + 1, options.game, "", 0});
            if (!writeFile(ripDir + file + ".vgz", s.vgz.data(), s.vgz.size()) ||
                !writeFile(ripDir + file + ".mp3", mp3.data(), mp3.size()))
                return 1;
            std::printf("%d: %.1f s%s\n", s.number, s.seconds,
                        s.loopSeconds > 0 ? (", loop " + std::to_string(s.loopSeconds) + " s").c_str() : ", ends");
        }
        std::printf("%zu songs\n", songs.size());
        return 0;
    }

    PceGame run;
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
