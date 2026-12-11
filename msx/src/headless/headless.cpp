// plumemu-headless with an MSX cartridge: the shared runner (common/src/headless) around the
// MSX. Run it with --help for the options.
#include "headless.h"

#include <cstdio>
#include <string>
#include <vector>

#include "../core/game_file.h"
#include "../core/level_reader.h"
#include "../core/msx.h"
#include "headless/headless_run.h"
#include "headless/headless_tools.h"

namespace plummsx {

using namespace plum::headless;

namespace {

const char* kUsage = R"(usage: plumemu-headless <game.rom|game.mx2> [options]

  game                  a cartridge (.rom, .mx1 or .mx2, or inside a .zip)

Running
  --frames N            frames to run (default 600); frames are numbered from 0
  --msx1                on the first MSX (a .mx1, or a game in an msx1 folder, runs on one
                        already)
  --msx2                on an MSX2 (any other game runs on one already)
  --mapper NAME         the cartridge's mapper, if it is not the one guessed: plain, konami,
                        konami-scc, ascii8 or ascii16
  --load-state FILE     start from this savestate (after loading the game)
  --read-level PREFIX   the level being played after the last frame, read from the game
                        (PREFIX_level.png), and where the screen is in it

Input
  --input FILE          input script (the buttons: up down left right a b for the triggers;
                        on the first pad also the keys: a space, b M, start F1, select Esc,
                        x Return, y N, l F2, r F3)
  --do "LINE"           one script line given on the command line (can repeat)

Netplay, output and checks as for the other consoles: --netplay-host, --netplay-join,
--png, --layers, --map, --png-every, --out-dir, --wav, --gif, --avi, --save-state, --dump-ram (the
RAM at C000-FFFF), --hash-log, --json, --quiet, --expect-hash, --expect-audio,
--expect-log, --cheat (E010:09).
)";

class MsxGame : public RunGame {
public:
    Msx msx;

    plum::ConsoleBase& console() override { return msx; }
    const std::vector<int16_t>& samples() override { return msx.audioSamples(); }
    bool writeRam(const std::string& path) override {
        std::vector<uint8_t> ram(0x4000);
        for (size_t i = 0; i < ram.size(); ++i) ram[i] = msx.ramByte(static_cast<uint16_t>(0xC000 + i));
        return writeFile(path, ram.data(), ram.size());
    }
    std::string title() override { return {}; }
    std::string system() override { return msx.msx2() ? kMsx2SystemKey : kSystemKey; }
    bool pal() override { return false; }
    std::string readLevelOut;
    bool writeOutputs() override {
        if (readLevelOut.empty()) return true;
        // --read-level: the level being played, read from the game.
        bool ok = true;
        std::vector<plum::LevelMap::Scene> scenes;
        if (!readLevel(msx, scenes)) {
            std::fprintf(stderr, "no level to read (%s)\n", levelReaderFor(msx).empty() ? "the game has no level reader" : "not in a level now");
            ok = false;
        }
        for (const plum::LevelMap::Scene& s : scenes) {
            std::vector<uint8_t> png;
            const std::string path = readLevelOut + "_level.png";
            if (!plum::LevelMap::encodePng(s, plum::LevelMap::Look{}, png) || !writeFile(path, png.data(), png.size())) ok = false;
            else std::printf("level %s: %dx%d\n", s.name.c_str(), s.width, s.height);
        }
        LevelCamera camera;
        if (readCamera(msx, camera))
            std::printf("camera %s: %d,%d %dx%d\n", camera.level.c_str(), camera.x, camera.y, camera.width, camera.height);
        return ok;
    }
};

bool mapperByName(const std::string& name, Mapper* out) {
    static const struct {
        const char* name;
        Mapper mapper;
    } kNames[] = {{"plain", Mapper::Plain},
                  {"konami", Mapper::Konami},
                  {"konami-scc", Mapper::KonamiScc},
                  {"ascii8", Mapper::Ascii8},
                  {"ascii16", Mapper::Ascii16}};
    for (const auto& n : kNames)
        if (name == n.name) {
            *out = n.mapper;
            return true;
        }
    return false;
}

}  // namespace

int headlessMain(int argc, char** argv) {
    RunOptions o;
    int msx2 = -1;
    std::string readLevelOut;
    bool mapperGiven = false;
    Mapper mapper = Mapper::Plain;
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
        } else if (a == "--msx1") msx2 = 0;
        else if (a == "--msx2") msx2 = 1;
        else if (a == "--read-level") readLevelOut = args.value();
        else if (a == "--mapper") {
            mapperGiven = true;
            if (!mapperByName(args.value(), &mapper)) args.setMissing();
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

    MsxGame run;
    run.readLevelOut = readLevelOut;
    Msx& msx = run.msx;
    std::vector<uint8_t> rom;
    std::string error;
    msx.setMsx2(msx2 >= 0 ? msx2 == 1 : isMsx2Game(o.game));
    if (!readGameFile(o.game, rom, &error) || !msx.loadRom(std::move(rom), &error)) {
        std::fprintf(stderr, "cannot load %s: %s\n", o.game.c_str(), error.c_str());
        return 1;
    }
    if (mapperGiven) {
        msx.setMapper(mapper);
        msx.powerCycle();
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
    msx.setCheats(cheats);
    if (!o.stateIn.empty() && !loadStateFile(msx, o.stateIn)) return 1;
    msx.setSampleRate(44100);
    msx.clearAudio();
    return plum::headless::run(run, o);
}

}  // namespace plummsx
