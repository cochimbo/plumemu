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
        "(*.md, *.gen, *.smd, *.bin, *.32x, *.sms, *.gg, *.cue, *.chd, *.iso, *.gb, *.gbc, *.nes, *.sfc, *.smc, *.fig, *.swc, *.pce, *.ws, *.wsc, *.a26, *.a78, *.a52, *.lnx, *.gba, *.ngp, *.ngc, *.neo, *.col, *.rom, *.mx1, *.mx2, *.vb, *.vec, *.zip, *.7z)",
        "*.md;*.gen;*.smd;*.bin;*.32x;*.sms;*.gg;*.cue;*.chd;*.iso;*.gb;*.gbc;*.cgb;*.nes;*.sfc;*.smc;*.fig;*.swc;*.pce;*.ws;*.wsc;*.a26;*.a78;*.a52;*.lnx;*.lyx;*.gba;*.ngp;*.ngc;*.npc;*.neo;*.col;*.cv;*.rom;*.mx1;*.mx2;*.vb;*.vboy;*.vec;*.gam;*.zip;*.7z",
        plumemu::isGameFile,
        "Game Genie, Action Replay o Pro Action Replay"};
    return info;
}

// The consoles as the common code sees them (core/systems.h), by plumemu's numbers
// (core/system.h): Sega's, then Nintendo's, then the PC Engine, then the WonderSwans, then
// Atari's, the Neo Geo, then the Game Boy Advance and the Neo Geo Pockets, the ColecoVision
// and the MSXs, the Atari 5200, the Virtual Boy and the Vectrex.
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
    {"PC Engine", "PCEngine", 31, "NEC - PC Engine - TurboGrafx 16", "NEC - PC Engine - TurboGrafx 16"},
    {"PC Engine CD", "PCEngineCD", 114, nullptr, "NEC - PC Engine CD - TurboGrafx-CD"},
    {"WonderSwan", "WonderSwan", 45, "Bandai - WonderSwan", "Bandai - WonderSwan"},
    {"WonderSwan Color", "WonderSwanColor", 46, "Bandai - WonderSwan Color", "Bandai - WonderSwan Color"},
    {"Atari 2600", "Atari2600", 26, "Atari - 2600", "Atari - 2600"},
    {"Atari 7800", "Atari7800", 41, "Atari - 7800", "Atari - 7800"},
    {"Atari Lynx", "AtariLynx", 28, "Atari - Lynx", "Atari - Lynx"},
    {"Neo Geo", "NeoGeo", 142, nullptr, nullptr},
    {"Game Boy Advance", "GBA", 12, "Nintendo - Game Boy Advance", "Nintendo - Game Boy Advance"},
    {"Neo Geo Pocket", "NeoGeoPocket", 25, "SNK - Neo Geo Pocket", "SNK - Neo Geo Pocket"},
    {"Neo Geo Pocket Color", "NeoGeoPocketColor", 82, "SNK - Neo Geo Pocket Color", "SNK - Neo Geo Pocket Color"},
    {"ColecoVision", "ColecoVision", 48, "Coleco - ColecoVision", nullptr},
    {"MSX", "MSX", 113, "Microsoft - MSX", nullptr},
    {"MSX2", "MSX2", 116, "Microsoft - MSX2", nullptr},
    {"Atari 5200", "Atari5200", 40, "Atari - 5200", "Atari - 5200"},
    {"Virtual Boy", "VirtualBoy", 11, "Nintendo - Virtual Boy", "Nintendo - Virtual Boy"},
    {"Vectrex", "Vectrex", 102, "GCE - Vectrex", "GCE - Vectrex"},
};
static_assert(std::size(kSystems) == plumemu::kSystemCount);
}  // namespace

int systemCount() { return plumemu::kSystemCount; }

// The pad of the game being run, by the places of its buttons (frontend/buttons.h): a
// Sega one's or a Nintendo one's (whose Y, B, A, L, X, R and Select are where a Mega Drive
// pad has A, B, C, X, Y, Z and Mode).
const PadButtons& padButtons() {
    static const PadButtons kSega = {&PadState::up, &PadState::down, &PadState::left, &PadState::right,
                                     &PadState::a,  &PadState::b,    &PadState::c,    &PadState::start,
                                     &PadState::x,  &PadState::y,    &PadState::z,    &PadState::mode};
    static const PadButtons kNintendo = {&PadState::up, &PadState::down, &PadState::left, &PadState::right,
                                         &PadState::y,  &PadState::b,    &PadState::a,    &PadState::start,
                                         &PadState::l,  &PadState::x,    &PadState::r,    &PadState::select};
    // The PC Engine's I and II, Select and Run, the WonderSwan's A, B and Start, the Neo
    // Geo's and the Neo Geo Pocket's buttons, the 2600's fire and switches, the 5200's fire buttons and keys, the
    // ColecoVision's fire buttons and keypad, the MSX's triggers and keys, the Virtual Boy's
    // A, B, L, R, Start and Select and the Vectrex's four buttons are where a
    // Nintendo pad has them.
    return plumemu::family() == plumemu::Family::Sega ? kSega : kNintendo;
}

const SystemInfo* systemInfo(int system) {
    return system >= 0 && system < plumemu::kSystemCount ? &kSystems[system] : nullptr;
}

}  // namespace plum
