// plumemu-headless with a Neo Geo game: the shared runner (common/src/headless) around the
// console. Run it with --help for the options.
#include "headless.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "../core/game_file.h"
#include "../core/neogeo.h"
#include "../core/score.h"
#include "../core/songs.h"
#include "../core/vgm.h"
#include "core/mp3_encode.h"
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
  --dip HEX             the arcade board's DIP switches, in hex (01: setting mode, the BIOS's
                        menu; 40: free play); the test button is the pad's R

Running
  --frames N            frames to run (default 600); frames are numbered from 0
  --load-state FILE     start from this savestate (after loading the game)

Input
  --input FILE          input script (the buttons: up down left right, b a y x (the
                        Neo Geo's A B C D), start, select; p2.* for the second joystick)
  --do "LINE"           one script line given on the command line (can repeat)

Music
  --rip-songs DIR       Sacar canciones: every song of the game, each to DIR as a .vgz
                        with its loop, as an .mp3 (twice round it, faded out) and as a
                        MIDI (song01.vgz/.mp3/.mid...), with the instruments the MIDIs
                        play with in instruments.sf2; what it found to standard output
  --rip-range A-B       only the sound commands A to B (hex; default 04-FF)
  --rip-max S           the longest a song is recorded, in seconds (default 300)
  --vgm-wav IN OUT [--seconds S]
                        plays a Neo Geo .vgm or .vgz to OUT.wav (once, or S seconds with
                        its loop), no game needed; as the first option

Netplay, output and checks as for the other consoles: --netplay-host, --netplay-join,
--png, --layers, --map, --png-every, --out-dir, --wav, --gif, --avi, --save-state, --dump-ram,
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
    uint8_t dips = 0;
    std::string ripDir;
    SongRipper::Options ripOptions;
    if (argc < 2) {
        std::fputs(kUsage, stderr);
        return 2;
    }
    // A VGM to a WAV: the YM2610 alone.
    if (std::string(argv[1]) == "--vgm-wav") {
        if (argc < 4) {
            std::fputs("--vgm-wav IN OUT [--seconds S]\n", stderr);
            return 2;
        }
        const double seconds = argc >= 6 && std::string(argv[4]) == "--seconds" ? std::atof(argv[5]) : 0;
        std::vector<uint8_t> file;
        std::vector<int16_t> pcm;
        std::string error;
        if (!readFile(argv[2], file) || !renderVgm(file, seconds, 44100, &pcm, &error)) {
            std::fprintf(stderr, "--vgm-wav %s: %s\n", argv[2], error.empty() ? "cannot read it" : error.c_str());
            return 1;
        }
        return writeWav(argv[3], pcm, 44100) ? 0 : 1;
    }
    for (Args args(argc, argv); args.next();) {
        const std::string& a = args.arg();
        if (a == "--help" || a == "-h") {
            std::fputs(kUsage, stdout);
            return 0;
        } else if (o.parse(args)) {
        } else if (a == "--bios") {
            biosPath = args.value();
        } else if (a == "--rip-songs") {
            ripDir = args.value();
        } else if (a == "--rip-range") {
            unsigned first = 0, last = 0;
            if (std::sscanf(args.value().c_str(), "%x-%x", &first, &last) != 2 || first > last || last > 0xFF) {
                std::fprintf(stderr, "--rip-range wants A-B in hex (20-3F)\n");
                return 2;
            }
            ripOptions.first = static_cast<int>(first);
            ripOptions.last = static_cast<int>(last);
        } else if (a == "--rip-max") {
            ripOptions.maxSeconds = std::atof(args.value().c_str());
        } else if (a == "--aes") {
            kind = BiosKind::Aes;
        } else if (a == "--mvs") {
            kind = BiosKind::Mvs;
        } else if (a == "--dip") {
            dips = static_cast<uint8_t>(std::strtoul(args.value().c_str(), nullptr, 16));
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
    RomSet set;
    if (!ripDir.empty()) {
        if (!readRomSet(o.game, set, &error)) {
            std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.c_str());
            return 1;
        }
        std::vector<SongRipper::Song> songs;
        std::string report;
        const bool ok = SongRipper::run(set, bios, ripOptions, nullptr, &songs, &error, &report);
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::u8path(ripDir), ec);
        std::fputs(report.c_str(), stdout);
        if (!ok) {
            std::fprintf(stderr, "--rip-songs: %s\n", error.c_str());
            return 1;
        }
        NeoGeoScores scores;
        for (size_t i = 0; i < songs.size(); ++i) {
            char name[32];
            std::snprintf(name, sizeof name, "song%02d.vgz", static_cast<int>(i + 1));
            const std::string path = ripDir + "/" + name;
            const std::vector<uint8_t> mp3 =
                plum::encodeMp3(SongRipper::render(songs[i]), 44100, plum::mp3Export().kbps, {name, set.name, "", static_cast<int>(i + 1)});
            const std::string mp3Path = path.substr(0, path.size() - 4) + ".mp3";
            if (!writeFile(path, songs[i].vgz.data(), songs[i].vgz.size()) || !writeFile(mp3Path, mp3.data(), mp3.size())) {
                std::fprintf(stderr, "cannot write %s\n", path.c_str());
                return 1;
            }
            std::printf("%s: command %02X, %.1f s%s\n", name, songs[i].number, songs[i].seconds,
                        songs[i].loopSeconds > 0 ? ", loops" : "");
            scores.add(songs[i].vgz);
            const std::vector<uint8_t> mid = scores.midi(scores.songs() - 1, name);
            if (!writeFile(path.substr(0, path.size() - 4) + ".mid", mid.data(), mid.size())) return 1;
        }
        const std::vector<uint8_t> sf2 = scores.soundFont(set.name);
        if (!writeFile(ripDir + "/instruments.sf2", sf2.data(), sf2.size())) return 1;
        std::printf("instruments.sf2: %zu FM patches, %zu ADPCM-A samples, %zu ADPCM-B samples\n", scores.fmPatches(),
                    scores.drums(), scores.samplesB());
        return 0;
    }
    run.ng.setBios(std::move(bios));
    run.ng.setDipSwitches(dips);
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
