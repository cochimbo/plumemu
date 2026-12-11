#pragma once

// What the window's main loop (common/src/frontend/main.cpp) needs to know of plumemu's
// consoles before anything else: which they are, how a game opens one, keeps its save and
// takes its cheats, and plumemu's own command-line options.
#include <memory>
#include <string>
#include <vector>

#include "../../../sega/src/core/md_width.h"
#include "../core/game_console.h"
#include "core/cheat_list.h"

namespace plumemu {

// The window's picture at 224 lines is this wide at 4:3 (the Mega Drive's, before the
// widescreen columns).
constexpr int kConsoleWidth = 320;
// A recording of the console's own picture: a Sega one as wide as H40 (an H32 picture is
// stretched to it, as on a TV), a Nintendo one as wide as the widest.
inline int recordWidth(const GameConsole& c) {
    return c.family() == Family::Sega ? plumsg::kMdMaxWidth : plum::VideoFrame::kMaxWidth;
}
// --filter takes lcd (the Game Boy's screen); the Spanish options of plumsg up to 0.0.31
// (--pantalla-completa, --region japon...) still work.
constexpr bool kLcdFilter = true;
constexpr bool kSpanishOptions = true;

// plumemu's own command-line options.
struct AppCommandLine {
    bool bios = false;    // --bios: start with the Mega CD BIOS window open
    bool editor = false;  // --instruments: start with the instrument editor open
    std::string track;    // --track f.vgm: and this track in it
    double seek = -1;     // --seek s: and at that second of it, playing
    bool score = false;   // --score: start with the Partitura open
    bool controls = false;  // --controls [console]: start with Opciones > Controles open, on that console or the game's
    int controlsSystem = -1;
    bool maps = false;    // --maps: start with Mapas de niveles open, extracting
    bool readLevel = false;  // --maps read: reading the level from the game instead
    bool mapOverlay = false;  // --maps overlay: the map over the game
    bool mapViewer = false;   // --maps viewer: the saved maps' viewer
    bool mapWindow = false;   // --maps window: the map in a window of its own
    int test = -1;        // --test-pattern [gb|gbc|nes|snes]: Nintendo's test pattern (a plumnin ConsoleSystem)
    // Takes argv[i] if it is one of these (and its value, moving i past it).
    bool parse(const std::string& a, int& i, int argc, char** argv);
    int testPattern() const { return test; }
};
extern const char* const kHelp;
extern const char* const kHelpSettings;       // --help-set: the head of the list of settings
extern const char* const kHelpSettingsShort;  // what --help adds about --set

// The console before any game: a Mega Drive with none, as plumsg had.
void newConsole(std::unique_ptr<GameConsole>& console);
// The console for that game (or Nintendo's test pattern of console `test`): the Mega Drive
// for a Sega one, a new console for a Nintendo one; false with the reason.
bool openConsole(std::unique_ptr<GameConsole>& console, const std::string& path, int test, std::string* error);
// The console after the game is closed.
void closeConsole(std::unique_ptr<GameConsole>& console);
// The game's name as its header gives it.
std::string consoleTitle(GameConsole& console);
// The codes that are on and valid, as the console takes them.
std::vector<CheatPatch> decodeCheats(GameConsole& console, const std::vector<Cheat>& cheats);
// The cartridge's battery-backed memory, or the Mega CD's backup RAM, in `path`.
void saveBattery(GameConsole& console, const std::string& path);
void loadBattery(GameConsole& console, const std::string& path);

}  // namespace plumemu
