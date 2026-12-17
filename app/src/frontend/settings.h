#pragma once

#include <array>
#include <istream>
#include <ostream>
#include <string>
#include <vector>

#include "../../../nintendo/src/core/gb/gb_look.h"
#include "../../../nintendo/src/core/pad.h"
#include "../../../sega/src/core/io.h"
#include "../core/system.h"
#include "../../../neogeo/src/core/game_file.h"
#include "../../../virtualboy/src/core/vip.h"
#include "render/renderer.h"
#include "controllers.h"
#include "frontend/input.h"
#include "frontend/settings_base.h"

namespace plumemu {

// Everything the menus change apart from the controls. Lives in plumemu.ini next to
// the [keyboard] / [gamepad] sections, under [interface], [video], [audio], [console],
// [speed], [states], [library], [bios], [network], [achievements], [screenscraper], [recent],
// [history] and [favorites].
// Ready-made widths for the widescreen: the columns on each side at the Mega Drive's 320
// pixels a line (VdpMd::wideColumnsFor) that make the picture that aspect, and its name. A
// Nintendo console gets its own columns for the same aspect (nintendoColumns).
struct Widescreen {
    int columns;
    const char* name;
};
constexpr Widescreen kWidescreens[] = {{0, "4:3"}, {32, "16:10"}, {53, "16:9"}};
constexpr int kWidescreenCount = 3;
// The columns at a Nintendo console's 256 pixels that make the aspect `columns` make at 320.
int nintendoColumns(int columns);

struct Settings : SettingsBase {
    // [library] system: the tabs of the consoles, by ConsoleSystem.
    static constexpr const char* kSystemKeys[kSystemCount] = {"megadrive", "32x",          "megacd", "mastersystem", "gamegear",
                                                              "gameboy",   "gameboycolor", "nes",    "snes",         "pcengine",
                                                              "pcenginecd", "wonderswan",  "wonderswancolor", "atari2600", "atari7800", "lynx",
                                                              "neogeo", "gba", "neogeopocket", "neogeopocketcolor",
                                                              "colecovision", "msx", "msx2", "atari5200", "virtualboy", "vectrex"};
    // [library] system: a maker's consoles together, by Family.
    static constexpr int kGroupCount = 10;
    // (The Virtual Boy's family has no tab of its own: it is under Nintendo's.)
    static constexpr const char* kGroupKeys[kGroupCount] = {"sega", "nintendo", "nec", "bandai", "atari", "snk", "coleco", "msxs",
                                                            "nintendovb", "gce"};
    // What [library]'s comment says after the program's name.
    static constexpr const char* kLibraryComment =
        " opens without a game. system: the chosen tab (all, history, favorites, sega, nintendo, nec,\n"
        "# bandai, atari, snk, coleco, msxs, gce, megadrive, 32x,\n"
        "# megacd, mastersystem, gamegear, gameboy, gameboycolor, nes, snes, pcengine, pcenginecd,\n"
        "# wonderswan, wonderswancolor, atari2600, atari7800, lynx, neogeo, gba, neogeopocket\n"
        "# neogeopocketcolor, colecovision, msx, msx2, atari5200, virtualboy or vectrex). view: grid, list or boxes.\n"
        "# details: the right-hand panel with the chosen game's data.\n";

    // The synthesizer: the music played as General MIDI instruments on a SoundFont (Sega's
    // FM and PSG through the Roland sound, Nintendo's chips through its synthesizer).
    bool synth = false;
    std::string soundfont;  // empty: the one that comes with plumemu
    int chipMix = 0;        // how much of the chips' own music stays, 0-100
    int reverb = 40;        // 0-100
    int chorus = 20;        // 0-100
    std::array<int, 5> equalizer{};  // the Roland sound's, dB per band (RolandSound::kEqBands), -12..12
    bool effectsOriginal = true;  // the game's sound effects keep the chips' sound
    bool compareSound = true;     // the Roland sound's instruments tuned by comparing sounds
    Region region = Region::Auto;
    // The Game Boy: the model it runs on (and shows its screen as), a palette for the screen on its own
    // (plumnin::gb::Palette; Auto is the model's), and the four colours of the player's own.
    plumnin::gb::Model gbModel = plumnin::gb::Model::Auto;
    int gbPalette = plumnin::gb::PaletteAuto;
    plumnin::gb::Shades gbCustom = plumnin::gb::kDefaultCustom;
    // What is plugged into the ports of each console (controllers.h says what each takes).
    AllPorts ports = defaultPorts();
    PortDevices& portsOf(ConsoleSystem s) { return ports[static_cast<size_t>(s)]; }
    const PortDevices& portsOf(ConsoleSystem s) const { return ports[static_cast<size_t>(s)]; }
    bool smsFm = false;  // the Master System's FM sound unit on every console, not only Japanese ones
    // How the Virtual Boy's two eyes are shown: both in red and cyan, or one of them in red.
    plumvb::Stereo vbStereo = plumvb::Stereo::Anaglyph;
    // The Vectrex's overlays (the game's picture over the screen, when there is one).
    bool vectrexOverlay = true;
    // The Mega CD's BIOS for each region (Japan, USA, Europe); plumemu does not include them.
    std::array<std::string, 3> cdBios;
    // The PC Engine CD's: a System Card (a HuCard image), which its discs boot from.
    std::string pceSystemCard;
    // The Lynx's boot ROM (lynxboot.img, 512 bytes), which its cartridges start with.
    std::string lynxBoot;
    // The Neo Geo's BIOS set (MAME's neogeo.zip; empty: the one beside each game), and which of
    // its BIOS to use: a home console's (AES), an arcade board's (MVS) or the Universe BIOS.
    std::string neoGeoBios;
    plumneo::BiosKind neoGeoBiosKind = plumneo::BiosKind::Aes;
    // The arcade board's DIP switches (the MVS only): the setting mode, which opens the BIOS's menu
    // (difficulty, blood, continues...), and free play.
    bool neoGeoDipSetting = false;
    bool neoGeoFreePlay = false;
    // The Game Boy Advance's BIOS (gba_bios.bin, 16 KB): its games start with its logo.
    std::string gbaBios;
    // The ColecoVision's BIOS (coleco.rom, 8 KB; empty: the one beside each game, else
    // plumemu's few bytes, which start the cartridge without Coleco's screen).
    std::string colecoBios;
    // The Atari 5200's BIOS (5200.rom, 2 KB; empty: the one beside each game, else plumemu's
    // own, which games call the same way).
    std::string atari5200Bios;
    // The Vectrex's BIOS (8 KB; empty: vectrex.bin beside each game). Its games need it.
    std::string vectrexBios;

    // Reads the sections it knows from `path`, ignoring the rest.
    static Settings load(const std::string& path);
    // Applies the sections it knows from `in` onto `s`, leaving the rest of `s` as it is.
    static void parse(std::istream& in, Settings& s);
    // Rewrites the whole file: the controls from `input` plus these settings.
    bool save(const std::string& path, const InputConfig& input) const;
    // Writes every section of these settings (not the controls), with comments.
    void write(std::ostream& out) const;

    // What settings_ini.cpp (common) leaves to this program: the keys of [audio] past the
    // volume, [console] and the sections only it has, and the lines it writes for them.
    void parseKey(const std::string& section, const std::string& key, const std::string& value);
    void writeAudio(std::ostream& out) const;
    void writeConsole(std::ostream& out) const;
    void writeAfterLibrary(std::ostream& out) const;
};

}  // namespace plumemu
