#pragma once

// plumemu's consoles: Sega's (the sega/ core, namespace plumsg), Nintendo's (the
// nintendo/ core, namespace plumnin), the PC Engine (the pcengine/ core, namespace
// plumpce), the WonderSwan (the wonderswan/ core, namespace plumws) and Atari's (the atari/
// core, namespace plumatari: the 2600, the 7800 and the Lynx), the Neo Geo (the neogeo/
// core, namespace plumneo), the Neo Geo Pocket (the ngpocket/ core, namespace plumngp), the
// ColecoVision (the coleco/ core, namespace plumcv) and the MSX (the msx/ core, namespace
// plummsx), in one list. A
// console's number is its plumsg ConsoleSystem (0-4), its plumnin ConsoleSystem plus
// kNintendoFirst (5-8), 9 and 10 for the PC Engine and the PC Engine CD, and 11 and 12 for
// the WonderSwan and the WonderSwan Color, 13, 14 and 15 for the Atari 2600, 7800 and Lynx,
// 16 for the Neo Geo. The Game Boy Advance, Nintendo's too, came later: 17 (plumnin's 4), so
// that the numbers of the rest stay as they were (the library's folders are named by them),
// and the Neo Geo Pocket and the Neo Geo Pocket Color later still: 18 and 19, SNK's with the
// Neo Geo (a family is a maker: its tab in the library); then the ColecoVision, 20, and the
// MSX and MSX2, 21 and 22, each with a tab of its own; and the Atari 5200, 23, Atari's with
// the others; then the Virtual Boy (the virtualboy/ core, namespace plumvb), 24, a family of
// its own (its core) under Nintendo's tab (makerOf); then the Vectrex (the vectrex/ core,
// namespace plumvec), 25, with a tab of its own.
#include <cstdint>
#include <string>

#include "core/cheat_list.h"
#include "../../../sega/src/core/system.h"
#include "../../../nintendo/src/core/system.h"

namespace plumemu {

// Who made the console a game is for, which says the core that runs it (SNK's: the Neo
// Geo's or the Neo Geo Pocket's, by the console).
enum class Family { Sega, Nintendo, PcEngine, WonderSwan, Atari, NeoGeo, Coleco, Msx, VirtualBoy, Vectrex };
constexpr int kFamilyCount = 10;
// Who made the family's consoles, for the library's tabs: "Sega", "Nintendo", "NEC", "Bandai",
// "Atari", "SNK", "Coleco", "MSX" (a standard many made), "Vectrex" (GCE's and Milton Bradley's).
inline const char* familyName(Family f) {
    switch (f) {
        case Family::Sega: return "Sega";
        case Family::Nintendo: return "Nintendo";
        case Family::PcEngine: return "NEC";
        case Family::WonderSwan: return "Bandai";
        case Family::Atari: return "Atari";
        case Family::NeoGeo: return "SNK";
        case Family::Coleco: return "Coleco";
        case Family::Msx: return "MSX";
        case Family::VirtualBoy: return "Nintendo";
        case Family::Vectrex: return "Vectrex";
    }
    return "";
}

constexpr int kNintendoFirst = plumsg::kSystemCount;
// Nintendo's first four (plumnin's Game Boy Advance is apart, kGameBoyAdvance).
constexpr int kNintendoCount = 4;
constexpr int kPcEngineFirst = kNintendoFirst + kNintendoCount;
constexpr int kWonderSwanFirst = kPcEngineFirst + 2;
constexpr int kAtariFirst = kWonderSwanFirst + 2;
constexpr int kNeoGeoFirst = kAtariFirst + 3;
constexpr int kGameBoyAdvance = kNeoGeoFirst + 1;
constexpr int kNeoGeoPocketFirst = kGameBoyAdvance + 1;
constexpr int kColecoVision = kNeoGeoPocketFirst + 2;
constexpr int kMsxFirst = kColecoVision + 1;
constexpr int kAtari5200 = kMsxFirst + 2;
constexpr int kVirtualBoy = kAtari5200 + 1;
constexpr int kVectrex = kVirtualBoy + 1;
constexpr int kSystemCount = kVectrex + 1;

// plumemu's consoles, by those numbers.
enum class ConsoleSystem : uint8_t {
    MegaDrive = 0, Mega32X = 1, MegaCD = 2, MasterSystem = 3, GameGear = 4,
    GameBoy = 5, GameBoyColor = 6, Nes = 7, Snes = 8,
    PcEngine = 9, PcEngineCd = 10,
    WonderSwan = 11, WonderSwanColor = 12,
    Atari2600 = 13, Atari7800 = 14, Lynx = 15,
    NeoGeo = 16,
    GameBoyAdvance = 17,
    NeoGeoPocket = 18, NeoGeoPocketColor = 19,
    ColecoVision = 20,
    Msx = 21, Msx2 = 22,
    Atari5200 = 23,
    VirtualBoy = 24,
    Vectrex = 25
};
static_assert(static_cast<int>(ConsoleSystem::GameBoy) == kNintendoFirst && static_cast<int>(ConsoleSystem::Snes) == kPcEngineFirst - 1 &&
              static_cast<int>(ConsoleSystem::PcEngine) == kPcEngineFirst &&
              static_cast<int>(ConsoleSystem::PcEngineCd) == kWonderSwanFirst - 1 &&
              static_cast<int>(ConsoleSystem::WonderSwanColor) == kAtariFirst - 1 &&
              static_cast<int>(ConsoleSystem::Atari2600) == kAtariFirst &&
              static_cast<int>(ConsoleSystem::Lynx) == kNeoGeoFirst - 1 &&
              static_cast<int>(ConsoleSystem::NeoGeo) == kGameBoyAdvance - 1 &&
              static_cast<int>(ConsoleSystem::GameBoyAdvance) == kGameBoyAdvance &&
              static_cast<int>(ConsoleSystem::NeoGeoPocket) == kNeoGeoPocketFirst &&
              static_cast<int>(ConsoleSystem::ColecoVision) == kColecoVision &&
              static_cast<int>(ConsoleSystem::Msx) == kMsxFirst && static_cast<int>(ConsoleSystem::Atari5200) == kAtari5200 &&
              static_cast<int>(ConsoleSystem::VirtualBoy) == kVirtualBoy &&
              static_cast<int>(ConsoleSystem::Vectrex) == kVectrex && kSystemCount == kVectrex + 1);

// Which television the console is made for, as both cores number it.
enum class Region : uint8_t { Auto = 0, JapanNtsc = 1, UsaNtsc = 2, EuropePal = 3 };
inline plumsg::Region segaRegion(Region r) { return static_cast<plumsg::Region>(r); }
inline plumnin::Region nintendoRegion(Region r) { return static_cast<plumnin::Region>(r); }

inline ConsoleSystem fromSega(plumsg::ConsoleSystem s) { return static_cast<ConsoleSystem>(s); }
inline ConsoleSystem fromNintendo(plumnin::ConsoleSystem s) {
    if (s == plumnin::ConsoleSystem::GameBoyAdvance) return ConsoleSystem::GameBoyAdvance;
    return static_cast<ConsoleSystem>(kNintendoFirst + static_cast<int>(s));
}
inline Family familyOf(ConsoleSystem s) {
    const int n = static_cast<int>(s);
    return n == kVectrex ? Family::Vectrex
           : n == kVirtualBoy ? Family::VirtualBoy
           : n == kAtari5200 ? Family::Atari
           : n >= kMsxFirst ? Family::Msx
           : n == kColecoVision ? Family::Coleco
           : n >= kNeoGeoPocketFirst ? Family::NeoGeo
           : n == kGameBoyAdvance ? Family::Nintendo
           : n >= kNeoGeoFirst ? Family::NeoGeo
           : n >= kAtariFirst ? Family::Atari
           : n >= kWonderSwanFirst ? Family::WonderSwan
           : n >= kPcEngineFirst ? Family::PcEngine
           : n >= kNintendoFirst ? Family::Nintendo
                                 : Family::Sega;
}
// Who made it, for the library's tabs and the lists of consoles: its family, but the Virtual
// Boy's is Nintendo (a core of its own, the same maker).
inline Family makerOf(Family f) { return f == Family::VirtualBoy ? Family::Nintendo : f; }
inline Family makerOf(ConsoleSystem s) { return makerOf(familyOf(s)); }
// The core's own number of a console of its family.
inline plumsg::ConsoleSystem toSega(ConsoleSystem s) { return static_cast<plumsg::ConsoleSystem>(s); }
// A Neo Geo Pocket of either kind (the Neo Geo Pocket's core), not the Neo Geo.
inline bool isNeoGeoPocket(ConsoleSystem s) {
    return s == ConsoleSystem::NeoGeoPocket || s == ConsoleSystem::NeoGeoPocketColor;
}
inline plumnin::ConsoleSystem toNintendo(ConsoleSystem s) {
    if (s == ConsoleSystem::GameBoyAdvance) return plumnin::ConsoleSystem::GameBoyAdvance;
    return static_cast<plumnin::ConsoleSystem>(static_cast<int>(s) - kNintendoFirst);
}

// "Mega Drive", "32X", "Mega CD", "Master System", "Game Gear", "Game Boy", "Game Boy Color",
// "NES", "Super Nintendo", "PC Engine", "PC Engine CD", "WonderSwan", "WonderSwan Color",
// "Atari 2600", "Atari 7800", "Atari Lynx", "Neo Geo", "Game Boy Advance", "Neo Geo Pocket",
// "Neo Geo Pocket Color", "ColecoVision", "MSX", "MSX2", "Atari 5200", "Virtual Boy", "Vectrex".
const char* systemName(ConsoleSystem s);
// The same without spaces, for file and folder names: "MegaDrive"... "SNES".
const char* systemKey(ConsoleSystem s);
// Which console a game file is for (each core's detectSystem).
ConsoleSystem detectSystem(const std::string& path);

// The core that opens `path`, by its name: a Game Boy, NES or Super Nintendo cartridge
// (.gb .gbc .cgb .nes .sfc .smc, or a .zip with one inside) is Nintendo's, a HuCard
// (.pce, or a .zip with one) or a PC Engine CD (a .cue or .chd that says so) the PC
// Engine's, a .ws or .wsc (or a .zip with one) the WonderSwan's, a .a26 or .a78 (or a .zip
// with one) Atari's, as is a .a52 (or a 5200 cartridge in a .bin), a MAME set of a Neo Geo game (a .zip) and a .ngp, .ngc or .npc (or a
// .zip with one) SNK's, a .col or .cv (or a .zip with one) the ColecoVision's, an MSX
// cartridge (.rom with its header, .mx1, .mx2, or a .zip with one) the MSX's (an MSX2's but
// for a .mx1 or a game in an msx1 folder), a .vb (or a .zip with one) the Virtual Boy's, a .vec or .gam (or a
// .bin that starts like one, or a .zip with one) the Vectrex's, anything else
// Sega's (which says so if it cannot open it either).
Family familyOf(const std::string& path);
// A Neo Geo Pocket's game (.ngp, .ngc, .npc, or a .zip with one).
bool isNeoGeoPocketGame(const std::string& path);
// A file either core opens.
bool isGameFile(const std::string& path);

// Whether plumemu takes out the songs of that console's games (Sacar canciones, the
// instrument editor): not those of the oldest consoles (a few crude tones), nor the discs'
// (`disc`: a Mega CD or PC Engine CD disc or an MSU-MD cartridge), whose music is CD audio.
bool songsSupported(ConsoleSystem s, bool disc = false);
// Of those, the ones whose songs the app takes out by itself (the Neo Geo, the Game Boy Advance,
// the PC Engine, the WonderSwan and the Lynx), not the Sega or Nintendo instrument editor: the
// Sega editor offers their Sacar canciones and lists what it left.
bool songsRippedByApp(ConsoleSystem s, bool disc = false);

// How that console's cheat codes are read, for the Trucos window even when no game of it
// is running, and their kinds, to show ("Game Genie (...) o Action Replay (...)").
plum::CheatDecoder cheatDecoderFor(ConsoleSystem s);
const char* cheatFormatsFor(ConsoleSystem s);

// The family of the game being run, for what the common code asks of "the program's"
// pad (padButtons): its 12 buttons are Sega's or Nintendo's (the PC Engine's too). Sega's
// until set.
void setFamily(Family family);
Family family();

}  // namespace plumemu
