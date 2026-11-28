#include "core/app_info.h"

#include <iterator>

#include "core/pad_state.h"
#include "core/systems.h"
#include "core/system.h"

// The version comes from CMake (PLUM_VERSION: the release's, else git describe's).
#ifndef PLUM_VERSION
#define PLUM_VERSION "dev"
#endif

namespace plum {

const AppInfo& appInfo() {
    static const AppInfo info{
        "plumemu", PLUM_VERSION, "plumemu", "plumemu", "plumemu.ini", "https://github.com/cochimbo/plumemu",
        "(*.md, *.gen, *.smd, *.bin, *.32x, *.sms, *.gg, *.cue, *.chd, *.iso, *.gb, *.gbc, *.nes, *.sfc, *.smc, *.zip)",
        "*.md;*.gen;*.smd;*.bin;*.32x;*.sms;*.gg;*.cue;*.chd;*.iso;*.gb;*.gbc;*.cgb;*.nes;*.sfc;*.smc;*.zip",
        plumemu::isGameFile,
        "Game Genie, Action Replay o Pro Action Replay"};
    return info;
}

// The consoles as the common code sees them (core/systems.h), by plumemu's numbers
// (core/system.h): Sega's, then Nintendo's.
namespace {
const SystemInfo kSystems[] = {
    {"Mega Drive", "MegaDrive", 1, "Sega - Mega Drive - Genesis", "Sega - Mega Drive - Genesis"},
    {"32X", "32X", 19, "Sega - 32X", "Sega - 32X"},
    {"Mega CD", "MegaCD", 20, nullptr, "Sega - Mega-CD - Sega CD"},
    {"Master System", "MasterSystem", 2, "Sega - Master System - Mark III", "Sega - Master System - Mark III"},
    {"Game Gear", "GameGear", 21, "Sega - Game Gear", "Sega - Game Gear"},
    {"Game Boy", "GameBoy", 9, "Nintendo - Game Boy", "Nintendo - Game Boy"},
    {"Game Boy Color", "GameBoyColor", 10, "Nintendo - Game Boy Color", "Nintendo - Game Boy Color"},
    {"NES", "NES", 3, "Nintendo - Nintendo Entertainment System", "Nintendo - Nintendo Entertainment System"},
    {"Super Nintendo", "SNES", 4, "Nintendo - Super Nintendo Entertainment System",
     "Nintendo - Super Nintendo Entertainment System"},
};
static_assert(std::size(kSystems) == plumemu::kSystemCount);
}  // namespace

int systemCount() { return plumemu::kSystemCount; }

// The pad of the game being run: Sega's (with C, Z and Mode) or Nintendo's (with L, R and
// Select), in the order each of plumsg and plumnin sent it over the network.
const PadButtons& padButtons() {
    static const PadButtons kSega = {&PadState::up, &PadState::down, &PadState::left, &PadState::right,
                                     &PadState::a,  &PadState::b,    &PadState::c,    &PadState::start,
                                     &PadState::x,  &PadState::y,    &PadState::z,    &PadState::mode};
    static const PadButtons kNintendo = {&PadState::up, &PadState::down, &PadState::left,   &PadState::right,
                                         &PadState::a,  &PadState::b,    &PadState::x,      &PadState::y,
                                         &PadState::l,  &PadState::r,    &PadState::select, &PadState::start};
    return plumemu::family() == plumemu::Family::Nintendo ? kNintendo : kSega;
}

const SystemInfo* systemInfo(int system) {
    return system >= 0 && system < plumemu::kSystemCount ? &kSystems[system] : nullptr;
}

}  // namespace plum
