#include "core/app_info.h"

#include <iterator>

#include "core/pad_state.h"
#include "core/system.h"
#include "core/systems.h"

// The version comes from CMake (PLUM_VERSION: the release's, else git describe's).
#ifndef PLUM_VERSION
#define PLUM_VERSION "dev"
#endif

namespace plum {

const AppInfo& appInfo() {
    static const AppInfo info{"plumnin", PLUM_VERSION, "plumnin", "plumnin", "plumnin.ini", "https://github.com/cochimbo/plumemu",
                              "(*.gb, *.gbc, *.nes, *.sfc, *.smc, *.fig, *.swc, *.gba, *.zip, *.7z)",
                              "*.gb;*.gbc;*.cgb;*.nes;*.sfc;*.smc;*.fig;*.swc;*.gba;*.zip;*.7z",
                              plumnin::isGameFile, "Game Genie o Pro Action Replay"};
    return info;
}

// The consoles as the code both programs share sees them (core/systems.h), in the
// order of ConsoleSystem.
namespace {
const SystemInfo kSystems[] = {
    {"Game Boy", "GameBoy", 9, "Nintendo - Game Boy", "Nintendo - Game Boy"},
    {"Game Boy Color", "GameBoyColor", 10, "Nintendo - Game Boy Color", "Nintendo - Game Boy Color"},
    {"NES", "NES", 3, "Nintendo - Nintendo Entertainment System", "Nintendo - Nintendo Entertainment System"},
    {"Super Nintendo", "SNES", 4, "Nintendo - Super Nintendo Entertainment System",
     "Nintendo - Super Nintendo Entertainment System"},
    {"Game Boy Advance", "GBA", 12, "Nintendo - Game Boy Advance", "Nintendo - Game Boy Advance"},
};
static_assert(std::size(kSystems) == plumnin::kSystemCount);
}  // namespace

int systemCount() { return plumnin::kSystemCount; }

const PadButtons& padButtons() {
    static const PadButtons kButtons = {&PadState::up, &PadState::down, &PadState::left, &PadState::right,
                                        &PadState::a, &PadState::b, &PadState::x, &PadState::y,
                                        &PadState::l, &PadState::r, &PadState::select, &PadState::start};
    return kButtons;
}

const SystemInfo* systemInfo(int system) {
    return system >= 0 && system < plumnin::kSystemCount ? &kSystems[system] : nullptr;
}

}  // namespace plum
