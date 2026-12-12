// plumnin-headless: the emulator without a window, sound card or GPU, for tests, CI and
// reproducing bugs. It runs a cartridge for a number of frames, feeds the
// pads from an input script and writes what was asked for: screenshots, the sound as
// WAV, a hash of every frame, savestates and memory dumps. It can also check the
// result against expected hashes and say on which frame a run first went different.
//
// Run it without arguments (or with --help) for the options and the script format.

#include <algorithm>
#include <cctype>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <set>
#include <string>
#include <vector>

#include "core/cheat_list.h"
#include "../core/console.h"
#include "../core/level_reader.h"
#include "../core/nes/nes.h"
#include "../core/gba/m4a.h"
#include "../core/songs.h"
#include "../core/song_export.h"
#include "miniz.h"
#include "net/udp.h"
#include "core/netplay.h"
#include "headless/headless_run.h"
#include "headless/headless_tools.h"
#include "headless.h"
#include "core/recording.h"
#include "../core/system.h"
#include "../core/test_console.h"

namespace plumnin {

using namespace plum::headless;

namespace {

// How the MP3 exports are rendered, with --mp3-loops, --mp3-fade and --mp3-max.
SongRender songRender() {
    SongRender how;
    const plum::Mp3Export& e = plum::mp3Export();
    how.loops = e.loops;
    how.fadeSeconds = e.fadeSeconds;
    how.maxSeconds = e.maxSeconds;
    return how;
}


const char* kUsage = R"(usage: plumnin-headless <game|--test-rom> [options]

  game                  cartridge (.gb .gbc .nes .sfc .smc .fig .swc, or inside a .zip)
  --test-rom            no game: the built-in test pattern (two planes, a sprite the
                        pad moves, a tone while A is held), for checking everything
                        around the consoles
  --system gb|gbc|nes|snes   with --test-rom: the console it looks like (default nes)

Running
  --frames N            frames to run (default 600); frames are numbered from 0
  --region jp|us|eu     force the console's region (default: what the game says)
  --no-pad2             nothing plugged into the second port (the script's p2 buttons do nothing)
  --zapper              the NES's Zapper in the second port (NES games), aimed by the script's
                        aim lines; p2.a is its trigger
  --super-scope         the Super Nintendo's Super Scope in the second port (its games), aimed by
                        the script's aim lines; p2.a Fire, p2.b Cursor, p2.start Pause, p2.x Turbo
  --no-sprite-limit     draw every sprite on a line (the option against flicker)
  --widescreen W:H      draw the picture W:H wide (16:9, 16:10) instead of 4:3
  --widescreen L,R      or with L more columns on the left and R on the right (up to 56)
  --overclock PERCENT   run the processor at 100-400% of its speed (default 100)
  --load-state FILE     start from this savestate (after loading the game)
  --firmware DIR        where the firmware of a cartridge's chip is (dsp1b.rom...), besides
                        the game's folder
  --cheat CODE          the console's Game Genie or Pro Action Replay code, several
                        joined with + (can repeat)

Input
  --input FILE          input script (see below)
  --do "LINE"           one script line given on the command line (can repeat)

Netplay (two plumemu over UDP, as the window's Red menu does)
  --netplay-host PORT   wait for the other player on this UDP port; this side is pad 1
  --netplay-join ADDR   join the host at ADDR (name or IP, :PORT, default 7845); pad 2
  --input-delay N       frames between a press and its effect (host's choice, default 2)
  --net-lag MS          hold each packet this side sends for MS milliseconds, and
  --net-loss PERCENT    drop this many of them, to try a slow or bad connection
  With either, the script's buttons for this side's pad drive it (p1.* on the host,
  p2.* on the guest) and only button and aim lines are allowed (the light gun is
  the guest's, in the second port: give --zapper or --super-scope to the host). A button on frame N takes
  effect on frame N as long as N is not below the input delay (those frames have no
  input), so both sides' scripts together, run without netplay, give the same
  frames: compare them with --hash-log and --expect-log. The game starts from the
  host's console when the guest arrives; the log has the frames both agreed on.

Output
  --png FILE            the last frame as PNG
  --layers PREFIX       also PREFIX_planeB.png, PREFIX_planeA.png, PREFIX_sprites.png
  --read-level PREFIX   the level being played after the last frame, read from the game
                        (Super Mario Bros., The Legend of Zelda, Metroid, Mega Man 2,
                        Super Metroid, Super Mario World, Link's Awakening DX, and the
                        rest the map viewer lists):
                        PREFIX_level.png, and PREFIX_background.png for a background
  --map PREFIX          the level's map, built from the frames run: PREFIX_scene01.png...
  --png-every N         a PNG every N frames, as frame_000123.png in --out-dir
  --out-dir DIR         where screenshots without a name go (default: .)
  --wav FILE            the whole run's sound (44100 Hz stereo)
  --mp3 FILE            a .vgm, .vgz or .spc exported as the instrument editor's Exportar a
                        MP3 does: round its loop twice and faded out (with --synth, through it)
  --synth SF2           the music through the synthesizer, on this SoundFont
  --synth-chip PERCENT  how loud the chip's own sound stays under it (default 0)
  --effects FILE        the sound effects' instruments (the effects.txt of --rip-songs):
                        they keep the chip's sound under --synth
  --list-songs          with --rip-songs: only list the songs (number, length, loop), writing
                        no files
  --mp3-bitrate KBPS    the MP3s' bit rate: 32 40 48 56 64 80 96 112 128 160 192 (default)
                        224 256 or 320
  --mp3-loops N         times round a song's loop in an MP3 (default 2)
  --mp3-fade S          seconds it fades out (default 8; 0 for none)
  --mp3-max S           the longest an MP3 can be, fade included (default 600)
  --rip-mp3             with --rip-songs (Game Boy, Color, NES and Super Nintendo): each song
                        also as an .mp3 (song 001.mp3...), twice round its loop and faded
                        out, as Exportar a MP3 does; with --synth SF2 through the
                        synthesizer (the effects found stay original), without it in the
                        chips' own sound (Original sound)
  --rip-only LIST       with --rip-songs: only those songs (the numbers in the file names:
                        1,5,12; a Super Nintendo one by its order), as files and .mp3
  --rip-songs DIR       Sacar canciones: every song of the game (Game Boy, Color and NES,
                        each to DIR as a .vgz with its loop; Super Nintendo as a .spc;
                        Game Boy Advance, with Nintendo's m4a driver, as a .mid and an
                        .mp3, with the instruments in instruments.sf2), then exit
  --vgm FILE            the run's music as a VGM (gzip-compressed, .vgz), as the
                        instrument editor records it (Game Boy, Color and NES)
  --spc FILE            the music as it is after the last frame, as an SPC (Super Nintendo)
  --gif FILE            the run as an animated GIF, as plumnin's Grabar GIF makes it
  --avi FILE            the run as a video with its sound (Motion JPEG and PCM)
                        (both at the console's own size, and not with netplay)
  --save-state FILE     a savestate after the last frame
  --dump-ram FILE       the memory RetroAchievements reads (the console's RAM) after
                        the last frame
  --hash-log FILE       one line per frame: frame, picture hash, sound hash
  --json FILE           the summary as JSON (- for standard output)
  --quiet               no summary on standard output

Checks (exit code 3 when one fails)
  --expect-hash HEX     the last frame's picture hash must be HEX
  --expect-audio HEX    the hash of the whole run's sound must be HEX
  --expect-log FILE     every frame must match this --hash-log; the first frame that
                        does not is reported

Input scripts: one command per line, # starts a comment.
  FRAMES BUTTONS...     hold the buttons during FRAMES; BUTTONS are up down left right
                        a b x y l r select start, for pad 2 written p2.a, p2.start...
  FRAMES screenshot [FILE]   PNG after the frame (frame_000123.png in --out-dir)
  FRAMES savestate FILE      savestate after the frame
  FRAMES loadstate FILE      load a savestate before the frame
  FRAMES dump-ram FILE       work RAM after the frame
  FRAMES hash                print the frame's hash
  FRAMES reset               press the reset button before the frame
  FRAMES power               switch off and on again before the frame
  FRAMES quit                stop after this frame
  FRAMES aim X Y             the light gun (--zapper, --super-scope) points at pixel X, Y of
                             the picture on those frames; on the others, off the screen
FRAMES is N (one frame), N-M (M included) or N+K (K frames from N). Lines with
buttons add up; a button is held only on the frames its lines cover.

  # wait for the title, press Start, walk right while jumping
  120+4    start
  300-420  right
  330+10   right a
  420      screenshot level.png
  600      quit

Exit codes: 0 fine, 1 could not load or write something, 2 bad arguments or
script, 3 a check failed.
)";

}  // namespace

// The instruments the synthesizer heard and what each sounds as.
static void printInstruments(SynthMusic& synth) {
    for (const auto& [fp, seen] : synth.seen()) {
        const SynthMusic::Assignment a = synth.assignmentFor(fp);
        const SynthMusic::Traits& t = seen.traits;
        std::printf("instrument %08x: %d notes %d-%d voices %02x | %s%s %.2fs bright %.2f fund %.2f odd %.2f rough %.0f Hz strike %.5f"
                    " | held %d decayed %d swelled %d -> ",
                    fp, seen.notes, seen.low, seen.high, seen.voices, t.pitched ? "pitched" : "unpitched",
                    t.looped ? " looped" : "", t.seconds, t.brightness, t.fundamental, t.odd, t.roughHz, t.strike, seen.heard.held,
                    seen.heard.decayed, seen.heard.swelled);
        if (a.original) std::printf("original\n");
        else if (a.drum >= 0) std::printf("drum %d %s\n", a.drum, SynthMusic::drumName(a.drum) ? SynthMusic::drumName(a.drum) : "");
        else std::printf("%d %s%s\n", a.program, SynthMusic::programName(a.program), a.octave ? " (octave shifted)" : "");
    }
}


namespace {

// What only plumnin knows about the game being run: its console, the synthesizer and the
// music it records.
class NintendoGame : public RunGame {
public:
    std::unique_ptr<Console> console_;
    SynthMusic synth;
    VgmWriter vgm;
    std::string vgmOut, spcOut, synthFont, readLevelOut;

    ConsoleBase& console() override { return *console_; }
    const std::vector<int16_t>& samples() override { return console_->audio().samples(); }
    bool writeRam(const std::string& path) override {
        std::vector<uint8_t> ram;
        for (const MemoryRegion& m : console_->memoryMap()) ram.insert(ram.end(), m.data, m.data + m.size);
        return writeFile(path, ram.data(), ram.size());
    }
    bool writeOutputs() override {
        bool ok = true;
        if (!readLevelOut.empty()) {
            // --read-level: the level being played, read from the game (Super Mario Bros.,
            // Zelda, Metroid, Mega Man 2, Super Metroid, Super Mario World, Link's Awakening).
            std::vector<plum::LevelMap::Scene> scenes;
            if (!readLevel(*console_, scenes)) {
                std::fprintf(stderr, "no level to read (%s)\n",
                             levelReaderFor(*console_).empty() ? "the game has no level reader" : "not in a level now");
                ok = false;
            }
            for (const plum::LevelMap::Scene& s : scenes) {
                std::vector<uint8_t> png;
                const std::string path = readLevelOut + (s.background ? "_background.png" : "_level.png");
                if (!plum::LevelMap::encodePng(s, plum::LevelMap::Look{}, png) || !writeFile(path, png.data(), png.size())) ok = false;
                else std::printf("level %s%s: %dx%d\n", s.name.c_str(), s.background ? " (background)" : "", s.width, s.height);
            }
            LevelCamera camera;
            if (readCamera(*console_, camera))
                std::printf("camera %s: %d,%d %dx%d\n", camera.level.c_str(), camera.x, camera.y, camera.width, camera.height);
        }
        if (!vgmOut.empty()) {
            console_->recordMusic(nullptr);
            const std::vector<uint8_t> file = vgm.finish({});
            if (!writeFile(vgmOut, file.data(), file.size())) ok = false;
        }
        if (!spcOut.empty()) {
            const std::vector<uint8_t> file = console_->musicSnapshot("", 0);
            if (file.empty()) std::fprintf(stderr, "--spc: this console's music cannot be saved as an SPC\n");
            if (file.empty() || !writeFile(spcOut, file.data(), file.size())) ok = false;
        }
        return ok;
    }
    // The light gun in the second port: where the script aims it, and the second pad's
    // buttons as its own (A the trigger, B Cursor, Start Pause, X Turbo).
    void aim(const PadState&, const PadState& pad2) override {
        if (!isLightGun(console_->padType(1))) return;
        GunState g;
        g.x = pad2.aimX;
        g.y = pad2.aimY;
        g.trigger = pad2.a;
        g.cursor = pad2.b;
        g.pause = pad2.start;
        g.turbo = pad2.x;
        console_->setGun(1, g);
    }
    std::string title() override { return console_->title(); }
    std::string system() override { return systemKey(console_->system()); }
    bool pal() override { return console_->effectiveRegion() == Region::EuropePal; }
    // With --synth: the instruments it heard and what each sounds as.
    void printDetails() override {
        if (!synthFont.empty()) printInstruments(synth);
    }
};

}  // namespace

int headlessMain(int argc, char** argv) {
    RunOptions o;
    ConsoleSystem testSystem = ConsoleSystem::Nes;
    PadType gun = PadType::Pad;  // --zapper or --super-scope
    long synthChip = 0;
    bool listSongs = false;
    std::string synthFont, ripDir, spcOut, effectsFile, readLevelOut, ripOnly;
    bool ripMp3 = false;
    int wideLeft = 0, wideRight = 0;
    Region region = Region::Auto;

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
        } else if (a == "--region") {
            const std::string r = args.value();
            if (r == "jp" || r == "japan") region = Region::JapanNtsc;
            else if (r == "us" || r == "usa") region = Region::UsaNtsc;
            else if (r == "eu" || r == "europe" || r == "pal") region = Region::EuropePal;
            else args.setMissing();
        } else if (a == "--pal") region = Region::EuropePal;
        else if (a == "--system") {
            const std::string v = args.value();
            if (v == "gb") testSystem = ConsoleSystem::GameBoy;
            else if (v == "gbc") testSystem = ConsoleSystem::GameBoyColor;
            else if (v == "nes") testSystem = ConsoleSystem::Nes;
            else if (v == "snes") testSystem = ConsoleSystem::Snes;
            else args.setMissing();
        }
        else if (a == "--widescreen") {
            const std::string v = args.value();
            int w = 0, h = 0;
            if (std::sscanf(v.c_str(), "%d:%d", &w, &h) == 2 && w > 0 && h > 0) wideLeft = wideRight = wideColumnsFor(w, h);
            else if (std::sscanf(v.c_str(), "%d,%d", &wideLeft, &wideRight) != 2 || wideLeft < 0 || wideRight < 0) args.setMissing();
        }
        else if (a == "--firmware") Console::setFirmwareFolders({args.value()});
        else if (a == "--zapper") gun = PadType::Zapper;
        else if (a == "--super-scope") gun = PadType::SuperScope;
        else if (a == "--synth") synthFont = args.value();
        else if (a == "--synth-chip") args.number(&synthChip);
        else if (a == "--effects") effectsFile = args.value();
        else if (a == "--rip-songs") ripDir = args.value();
        else if (a == "--rip-mp3") ripMp3 = true;
        else if (a == "--list-songs") listSongs = true;
        else if (a == "--rip-only") ripOnly = args.value();
        else if (a == "--spc") spcOut = args.value();
        else if (a == "--read-level") readLevelOut = args.value();
        else if (a.size() > 2 && a.compare(0, 2, "--") == 0 && a != "--test-rom") {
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
    const std::string &game = o.game, &wav = o.wav, &mp3Out = o.mp3Out;
    const long frames = o.frames;
    const bool quiet = o.quiet;
    if (game.empty()) {
        std::fputs(kUsage, stderr);
        return 2;
    }
    if (const int code = o.loadInput(); code >= 0) return code;
    const bool netplay = o.netplay();

    // A VGM instead of a game: it plays for as long as --frames at 60 a second, to --wav.
    auto endsWith = [](const std::string& s, const char* end) {
        const size_t n = std::strlen(end);
        return s.size() >= n && std::equal(s.end() - static_cast<long>(n), s.end(), end,
                                           [](char a, char b) { return std::tolower(a) == b; });
    };
    if (endsWith(game, ".vgm") || endsWith(game, ".vgz") || endsWith(game, ".spc")) {
        std::vector<uint8_t> data;
        VgmFile file;
        std::string error;
        if (!readFile(game, data) || !file.parse(std::move(data), &error)) {
            std::fprintf(stderr, "cannot load %s: %s\n", game.c_str(), error.empty() ? "cannot read it" : error.c_str());
            return 1;
        }
        VgmPlayer player;
        player.load(std::move(file));
        SynthMusic synth;
        if (!synthFont.empty()) {
            if (!readFile(synthFont, data) || !synth.loadSoundfont(data)) {
                std::fprintf(stderr, "cannot load SoundFont %s\n", synthFont.c_str());
                return 1;
            }
            player.setSynth(&synth, static_cast<int>(synthChip));
        }
        std::vector<int16_t> out;
        if (!mp3Out.empty()) {
            // As the instrument editor exports it: the rules by the whole song first.
            if (!synthFont.empty()) {
                synth.forget();
                synth.learn(VgmPlayer::instruments(player.file()));
            }
            const VgmFile song = player.file();
            if (!renderSong(song, synthFont.empty() ? nullptr : &synth, synthFont.empty() ? 100 : static_cast<int>(synthChip),
                            songRender(), &out)) return 1;
            const std::vector<uint8_t> mp3 = encodeMp3(out, 44100, plum::mp3Export().kbps, {song.title, song.game, "", 0});
            if (mp3.empty() || !writeFile(mp3Out, mp3.data(), mp3.size())) return 1;
            if (!wav.empty() && !writeWav(wav, out, 44100)) return 1;
            if (!quiet) std::printf("%s: %.1f s to %s\n", game.c_str(), out.size() / 2 / 44100.0, mp3Out.c_str());
            return 0;
        }
        for (long i = 0; i < frames && !player.finished(); ++i) player.play(1.0 / 60.0, 44100, out);
        if (!wav.empty() && !writeWav(wav, out, 44100)) return 1;
        if (!synthFont.empty() && !quiet) printInstruments(synth);
        if (!quiet)
            std::printf("%s: %.1f s of %.1f (loop %.1f s), \"%s\" from \"%s\"\n", game.c_str(), player.position(),
                        player.file().seconds(), player.file().loopSamples / 44100.0, player.file().title.c_str(),
                        player.file().game.c_str());
        return 0;
    }

    if (!ripDir.empty()) {
        std::vector<uint8_t> rom;
        std::string name, error, report;
        if (!readRomFile(game, rom, &name, &error)) {
            std::fprintf(stderr, "cannot load %s: %s\n", game.c_str(), error.c_str());
            return 1;
        }
        if (looksGba(rom)) {
            // The Advance's songs are scores (Nintendo's m4a driver): a MIDI, an MP3 and the
            // instruments' SoundFont.
            std::vector<m4a::Song> songs;
            if (!m4a::findSongs(rom, &songs, &error)) {
                std::fprintf(stderr, "%s\n", error.c_str());
                return 1;
            }
            std::filesystem::create_directories(ripDir);
            const std::vector<uint8_t> font = m4a::soundFont(rom, songs, name);
            if (!writeFile(ripDir + "/instruments.sf2", font.data(), font.size())) return 1;
            const std::vector<uint32_t> groups = m4a::voiceGroups(songs);
            for (const m4a::Song& s : songs) {
                char file[64];
                std::snprintf(file, sizeof file, "/song %03d", s.number);
                const int bank = static_cast<int>(std::find(groups.begin(), groups.end(), s.voiceGroup) - groups.begin());
                const std::vector<uint8_t> mid = m4a::songMidi(rom, s, bank, file + 1);
                std::vector<int16_t> pcm;
                m4a::renderSong(rom, s, {}, &pcm);
                const std::vector<uint8_t> mp3 = encodeMp3(pcm, 44100, plum::mp3Export().kbps, {file + 1, name, "", 0});
                if (!writeFile(ripDir + file + ".mid", mid.data(), mid.size()) ||
                    !writeFile(ripDir + file + ".mp3", mp3.data(), mp3.size()))
                    return 1;
                uint32_t sum = 0;
                for (int16_t v : pcm) sum = sum * 31 + static_cast<uint16_t>(v);
                std::printf("%d: %d tracks, %.1f s%s, audio %08x\n", s.number, s.tracks, s.seconds,
                            s.loopSeconds > 0 ? (", loop from " + std::to_string(s.loopStart) + " s").c_str() : ", ends", sum);
            }
            std::printf("%zu songs, %zu instrument banks\n", songs.size(), groups.size());
            return 0;
        }
        SongRipper::Options options;
        SongRipper::Progress progress;
        std::vector<SongRipper::Song> songs;
        const auto t0 = std::chrono::steady_clock::now();
        std::set<uint32_t> effects;
        const bool ok = SongRipper::run(rom, options, &progress, &songs, &error, &report, &effects);
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::fputs(report.c_str(), stdout);
        if (!ok) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        if (!listSongs) std::filesystem::create_directories(ripDir);
        std::set<long> wanted;  // (empty: every song)
        for (size_t at = 0; at < ripOnly.size();) {
            char* stop = nullptr;
            const long n = std::strtol(ripOnly.c_str() + at, &stop, 10);
            if (stop == ripOnly.c_str() + at) {
                std::fprintf(stderr, "--rip-only needs song numbers, as 1,5,12\n");
                return 2;
            }
            wanted.insert(n);
            at = static_cast<size_t>(stop - ripOnly.c_str());
            while (at < ripOnly.size() && (ripOnly[at] == ',' || ripOnly[at] == ' ')) ++at;
        }
        SynthMusic ripSynth;
        if (ripMp3 && !synthFont.empty()) {
            std::vector<uint8_t> font;
            if (!readFile(synthFont, font) || !ripSynth.loadSoundfont(font)) {
                std::fprintf(stderr, "cannot load SoundFont %s\n", synthFont.c_str());
                return 1;
            }
            ripSynth.setSoundEffects(effects, true);
        }
        for (const SongRipper::Song& s : songs) {
            const long order = static_cast<long>(&s - songs.data()) + 1;
            if (!wanted.empty() && !wanted.count(s.spc ? order : s.number)) continue;
            char file[64];
            if (listSongs) {
                std::printf("%ld: %.1f s%s\n", s.spc ? order : s.number, s.seconds,
                            s.loopSeconds > 0 ? (", loop " + std::to_string(s.loopSeconds) + " s").c_str() : ", ends");
                continue;
            }
            // (An SPC by its order: the Super Nintendo's numbers repeat, one set of songs for
            // each part of the game.)
            if (s.spc) std::snprintf(file, sizeof file, "/song %02d.spc", static_cast<int>(&s - songs.data()) + 1);
            else std::snprintf(file, sizeof file, "/song %03d.vgz", s.number);
            if (!writeFile(ripDir + file, s.vgz.data(), s.vgz.size())) return 1;
            if (ripMp3) {
                VgmFile vgm;
                std::string parseError;
                std::vector<uint8_t> bytes = s.vgz;
                if (!vgm.parse(std::move(bytes), &parseError)) {
                    std::fprintf(stderr, "%s: %s\n", file + 1, parseError.c_str());
                    return 1;
                }
                if (!synthFont.empty()) {
                    ripSynth.forget();
                    ripSynth.learn(VgmPlayer::instruments(vgm));
                }
                std::vector<int16_t> pcm;
                if (!renderSong(vgm, synthFont.empty() ? nullptr : &ripSynth, synthFont.empty() ? 100 : static_cast<int>(synthChip),
                                songRender(), &pcm)) return 1;
                const std::vector<uint8_t> mp3 = encodeMp3(pcm, 44100, plum::mp3Export().kbps, {vgm.title.empty() ? file + 1 : vgm.title, name, "", 0});
                std::string mp3File = file;
                mp3File = mp3File.substr(0, mp3File.find_last_of('.')) + ".mp3";
                if (mp3.empty() || !writeFile(ripDir + mp3File, mp3.data(), mp3.size())) return 1;
            }
            std::printf("%d: %.1f s%s%s\n", s.number, s.seconds,
                        s.loopSeconds > 0 ? (", loop " + std::to_string(s.loopSeconds) + " s").c_str() : ", ends",
                        s.request.empty() ? "" : (", asked with " + s.request).c_str());
        }
        // The sound effects' instruments, as the instrument editor keeps them.
        if (!effects.empty()) {
            std::string text;
            char line[16];
            for (uint32_t fp : effects) {
                std::snprintf(line, sizeof line, "%08x\n", fp);
                text += line;
            }
            if (!writeFile(ripDir + "/effects.txt", text.data(), text.size())) return 1;
            std::printf("%zu sound effect instruments\n", effects.size());
        }
        std::printf("%zu songs in %.1f s\n", songs.size(), took);
        return 0;
    }

    // The console.
    NintendoGame run;
    run.vgmOut = o.vgmOut;
    run.spcOut = spcOut;
    run.readLevelOut = readLevelOut;
    run.synthFont = synthFont;
    std::unique_ptr<Console>& console = run.console_;
    if (game == "--test-rom") {
        console = std::make_unique<TestConsole>(testSystem);
        console->loadRomData({0});
    } else {
        std::string error;
        console = openGame(game, &error);
        if (!console) {
            std::fprintf(stderr, "cannot load %s: %s\n", game.c_str(), error.c_str());
            return 1;
        }
        if (!console->loadNotice().empty()) std::fprintf(stderr, "%s\n", console->loadNotice().c_str());
    }
    Console& md = *console;
    md.setRegion(region);
    if (o.noPad2 && !netplay) md.setPadType(1, PadType::None);  // the guest plays on pad 2
    if (gun != PadType::Pad) {
        const ConsoleSystem s = md.system();
        if (gun == PadType::Zapper ? s != ConsoleSystem::Nes : s != ConsoleSystem::Snes) {
            std::fprintf(stderr, "%s\n", gun == PadType::Zapper ? "--zapper: only with an NES game"
                                                                 : "--super-scope: only with a Super Nintendo game");
            return 2;
        }
        md.setPadType(1, gun);
    }
    md.setUnlimitedSprites(o.noSpriteLimit);
    md.setWidescreen(wideLeft, wideRight);
    md.setOverclock(static_cast<int>(o.overclock));
    if (!o.cheats.empty()) {
        std::vector<CheatPatch> patches;
        for (const std::string& code : o.cheats) {
            std::vector<CheatPatch> p;
            std::string error;
            if (!decodeCheatCodes(code, md.cheatDecoder(), &p, &error)) {
                std::fprintf(stderr, "bad cheat %s: %s\n", code.c_str(), error.c_str());
                return 2;
            }
            patches.insert(patches.end(), p.begin(), p.end());
        }
        md.setCheats(patches);
    }
    if (!o.stateIn.empty() && !loadStateFile(md, o.stateIn)) return 1;

    md.setSampleRate(44100);
    SynthMusic& synth = run.synth;
    if (!synthFont.empty()) {
        std::vector<uint8_t> data;
        if (!readFile(synthFont, data) || !synth.loadSoundfont(data)) {
            std::fprintf(stderr, "cannot load SoundFont %s\n", synthFont.c_str());
            return 1;
        }
        md.setSynth(&synth, static_cast<int>(synthChip));
        if (!effectsFile.empty()) {
            std::vector<uint8_t> text;
            if (!readFile(effectsFile, text)) {
                std::fprintf(stderr, "cannot read %s\n", effectsFile.c_str());
                return 1;
            }
            std::set<uint32_t> effects;
            const std::string lines(text.begin(), text.end());
            for (size_t at = 0; at < lines.size();) {
                size_t end = lines.find('\n', at);
                if (end == std::string::npos) end = lines.size();
                if (const uint32_t fp = static_cast<uint32_t>(std::strtoul(lines.substr(at, end - at).c_str(), nullptr, 16)))
                    effects.insert(fp);
                at = end + 1;
            }
            synth.setSoundEffects(std::move(effects), true);
        }
    }
    md.audio().clearSamples();
    if (!o.vgmOut.empty() && !md.recordMusic(&run.vgm)) {
        std::fprintf(stderr, "--vgm: this console's music cannot be recorded\n");
        return 2;
    }
    return plum::headless::run(run, o);
}

}  // namespace plumnin
