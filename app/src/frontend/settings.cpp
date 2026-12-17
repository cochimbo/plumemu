// plumemu's own part of plumemu.ini: the synthesizer, the ports and the Mega CD BIOS. The
// rest is common/src/frontend/settings_ini.cpp.
#include "settings.h"

#include "core/i18n.h"
#include "core/ini_names.h"
#include "frontend/game_options.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace plumemu {

namespace {

using plum::ini::flag;
using plum::ini::kRegionNames;
using plum::ini::lower;
using plum::ini::yes;

// The consoles whose ports plumemu.ini keeps (ports_<console>): those where something
// else can be plugged in.
bool keepsPorts(int system) { return hasPortChoices(static_cast<ConsoleSystem>(system)); }

// plumsg's and plumnin's pad1, pad2 and nintendo_pad2 (and plumemu's up to 0.0.x), onto the
// consoles they were for: the Mega Drive's ports, and the Master System's controllers.
void oldSegaPort(Settings& s, int port, const std::string& value) {
    const std::string v = lower(value);
    Device md = v == "3" ? Device::Pad3 : Device::Pad6;
    if (port == 1 && (v == "0" || v == "none")) md = Device::None;
    else if (port == 1 && v == "menacer") md = Device::Menacer;
    else if (port == 1 && v == "justifier") md = Device::Justifier;
    for (ConsoleSystem c : {ConsoleSystem::MegaDrive, ConsoleSystem::MegaCD, ConsoleSystem::Mega32X})
        if (portTakes(c, port, md)) s.portsOf(c)[static_cast<size_t>(port)] = md;
    s.portsOf(ConsoleSystem::MasterSystem)[static_cast<size_t>(port)] =
        v == "phaser" ? Device::LightPhaser : v == "paddle" ? Device::Paddle : Device::SmsPad;
}

void oldNintendoPort(Settings& s, const std::string& value) {
    const std::string v = lower(value);
    s.portsOf(ConsoleSystem::Nes)[1] = v == "none" ? Device::None : v == "zapper" ? Device::Zapper : Device::Pad;
    s.portsOf(ConsoleSystem::Snes)[1] = v == "none" ? Device::None : v == "superscope" ? Device::SuperScope : Device::Pad;
}

constexpr const char* kBiosKeys[] = {"megacd_japan", "megacd_usa", "megacd_europe"};

}  // namespace

int nintendoColumns(int columns) {
    // plumnin's ready-made widths for 4:3, 16:10 and 16:9; else the same share of the line.
    static constexpr int kNintendo[kWidescreenCount] = {0, 26, 43};
    for (int i = 0; i < kWidescreenCount; ++i)
        if (kWidescreens[i].columns == columns) return kNintendo[i];
    return std::min((columns * 256 + 160) / 320, plum::VideoFrame::kMaxWideSide);
}

void Settings::parseKey(const std::string& section, const std::string& key, const std::string& value) {
    Settings& s = *this;
    if (section == "audio") {
        if (key == "mode") s.synth = iniName(lower(value)) == "synthesizer" || iniName(lower(value)) == "roland";
        else if (key == "soundfont") s.soundfont = value;
        else if (key == "chip_mix") s.chipMix = std::clamp(std::atoi(value.c_str()), 0, 100);
        else if (key == "reverb") s.reverb = std::clamp(std::atoi(value.c_str()), 0, 100);
        else if (key == "chorus") s.chorus = std::clamp(std::atoi(value.c_str()), 0, 100);
        else if (key == "equalizer") {
            std::array<int, 5> bands{};
            if (std::sscanf(value.c_str(), "%d , %d , %d , %d , %d", &bands[0], &bands[1], &bands[2], &bands[3],
                            &bands[4]) == 5)
                for (size_t i = 0; i < bands.size(); ++i) s.equalizer[i] = std::clamp(bands[i], -12, 12);
        }
        else if (key == "effects") s.effectsOriginal = iniName(lower(value)) == "original";
        else if (key == "compare_sound") s.compareSound = yes(value);
    } else if (section == "console") {
        if (key == "region") {
            for (int i = 0; i < 4; ++i)
                if (iniName(lower(value)) == kRegionNames[i]) s.region = static_cast<Region>(i);
        } else if (key == "pad1" || key == "pad2") {
            oldSegaPort(s, key == "pad1" ? 0 : 1, value);
        } else if (key == "nintendo_pad2") {
            oldNintendoPort(s, value);
        } else if (key.rfind("ports_", 0) == 0) {
            for (int system = 0; system < kSystemCount; ++system) {
                if (key.compare(6, std::string::npos, kSystemKeys[system]) != 0 || !keepsPorts(system)) continue;
                const ConsoleSystem c = static_cast<ConsoleSystem>(system);
                size_t at = 0;
                for (int port = 0; port < 2 && at <= value.size(); ++port) {
                    size_t comma = value.find(',', at);
                    if (comma == std::string::npos) comma = value.size();
                    std::string word = value.substr(at, comma - at);
                    word.erase(0, word.find_first_not_of(" \t"));
                    word.erase(word.find_last_not_of(" \t") + 1);
                    Device d;
                    if (deviceFromIni(lower(word), &d)) {
                        // "pad" is the Master System's pad on it, and a plain pad elsewhere.
                        if (d == Device::Pad || d == Device::SmsPad)
                            d = c == ConsoleSystem::MasterSystem ? Device::SmsPad : Device::Pad;
                        if (portTakes(c, port, d)) s.portsOf(c)[static_cast<size_t>(port)] = d;
                    }
                    at = comma + 1;
                }
            }
        } else if (key == "fm_master_system") {
            s.smsFm = yes(value);
        } else if (key == "virtualboy_stereo") {
            const std::string v = lower(value);
            s.vbStereo = v == "left" ? plumvb::Stereo::LeftEye : v == "right" ? plumvb::Stereo::RightEye : plumvb::Stereo::Anaglyph;
        } else if (key == "vectrex_overlay") {
            s.vectrexOverlay = yes(value);
        } else if (key == "gb_model") {
            plumnin::gb::Model m;
            if (plumnin::gb::modelFromIni(lower(value), &m)) s.gbModel = m;
        } else if (key == "gb_palette") {
            const int id = plumnin::gb::paletteFromIni(lower(value));
            if (id >= 0) s.gbPalette = id;
        } else if (key == "gb_custom") {
            // Four colours, lightest first: #RRGGBB, separated by commas.
            plumnin::gb::Shades colours = s.gbCustom;
            size_t at = 0;
            for (size_t i = 0; i < colours.size() && at < value.size(); ++i) {
                size_t comma = value.find(',', at);
                if (comma == std::string::npos) comma = value.size();
                std::string word = value.substr(at, comma - at);
                word.erase(0, word.find_first_not_of(" \t#"));
                word.erase(word.find_last_not_of(" \t") + 1);
                if (word.size() == 6 && word.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos)
                    colours[i] = 0xFF000000u | static_cast<uint32_t>(std::strtoul(word.c_str(), nullptr, 16));
                at = comma + 1;
            }
            s.gbCustom = colours;
        } else if (key == "overclock") {
            s.overclock = std::clamp(std::atoi(value.c_str()), 100, kMaxOverclock);
        } else if (key == "neogeo_dip_setting") {
            s.neoGeoDipSetting = yes(value);
        } else if (key == "neogeo_free_play") {
            s.neoGeoFreePlay = yes(value);
        }
    } else if (section == "bios") {
        for (int i = 0; i < 3; ++i)
            if (key == kBiosKeys[i]) s.cdBios[static_cast<size_t>(i)] = value;
        if (key == "pcengine_system_card") s.pceSystemCard = value;
        if (key == "lynx_boot") s.lynxBoot = value;
        if (key == "neogeo") s.neoGeoBios = value;
        if (key == "neogeo_bios") {
            const std::string v = lower(value);
            s.neoGeoBiosKind = v == "mvs" ? plumneo::BiosKind::Mvs : v == "unibios" ? plumneo::BiosKind::Unibios : plumneo::BiosKind::Aes;
        }
        if (key == "gba_bios") s.gbaBios = value;
        if (key == "coleco_bios") s.colecoBios = value;
        if (key == "atari5200_bios") s.atari5200Bios = value;
        if (key == "vectrex_bios") s.vectrexBios = value;
    }
}

void Settings::writeAudio(std::ostream& out) const {
    out << "# mode: original (the consoles' own sound chips) or synthesizer (their music on a SoundFont, like an\n"
        << "# SC-55). soundfont: your own .sf2 (empty: the one that comes with plumemu). chip_mix: how much of\n"
        << "# the original sound is heard under the synthesizer, 0 to 100. reverb and chorus: 0 to 100.\n"
        << "mode = " << (synth ? "synthesizer" : "original") << "\n"
        << "soundfont = " << soundfont << "\n"
        << "chip_mix = " << chipMix << "\n"
        << "reverb = " << reverb << "\n"
        << "chorus = " << chorus << "\n"
        << "# equalizer: the dB (-12 to 12) of bass, low mids, mids, high mids and treble (Sega consoles).\n"
        << "equalizer = " << equalizer[0] << ", " << equalizer[1] << ", " << equalizer[2] << ", " << equalizer[3]
        << ", " << equalizer[4] << "\n"
        << "# effects: original (sound effects sound as on the console) or synthesizer. Get songs has to\n"
        << "# have been used on the game to know which its effects are.\n"
        << "effects = " << (effectsOriginal ? "original" : "synthesizer") << "\n"
        << "# compare_sound: the instrument the rules give an FM sound (Sega consoles) is refined by quietly\n"
        << "# playing it and those of its SoundFont family, and keeping the closest.\n"
        << "compare_sound = " << flag(compareSound) << "\n";
}

namespace {
std::string hexColours(const plumnin::gb::Shades& colours) {
    std::string out;
    for (size_t i = 0; i < colours.size(); ++i) {
        char word[16];
        std::snprintf(word, sizeof word, "%s#%06X", i ? ", " : "", static_cast<unsigned>(colours[i] & 0xFFFFFF));
        out += word;
    }
    return out;
}
}  // namespace

void Settings::writeConsole(std::ostream& out) const {
    out << "# region: auto (the game's), japan, usa or europe.\n"
        << "region = " << kRegionNames[static_cast<int>(region)] << "\n"
        << "# ports_<console>: what is plugged into its ports, the first one first. Mega Drive, Mega CD and\n"
        << "# 32X: 6 or 3 (a pad of 6 or 3 buttons), or in the second port none, menacer or justifier (light\n"
        << "# guns, not on the 32X). Master System: pad, phaser (the Light Phaser) or paddle. NES and Super\n"
        << "# Nintendo, second port: pad, none, zapper (NES) or superscope (Super Nintendo). PC Engine:\n"
        << "# multitap (two pads) or pad (one). The other consoles always have their own pads.\n";
    for (int system = 0; system < kSystemCount; ++system) {
        if (!keepsPorts(system)) continue;
        const ConsoleControls& c = consoleControls(static_cast<ConsoleSystem>(system));
        out << "ports_" << kSystemKeys[system] << " =";
        for (size_t port = 0; port < c.ports.size() && port < 2; ++port)
            out << (port ? ", " : " ") << deviceIni(ports[static_cast<size_t>(system)][port]);
        out << "\n";
    }
    out
        << "# gb_model: the Game Boy the games run on and the screen they look on: auto (the cartridge's own),\n"
        << "# dmg, pocket, light, color, sgb or sgb2 (the Super Game Boys, with their border and palettes).\n"
        << "gb_model = " << plumnin::gb::modelIni(gbModel) << "\n"
        << "# gb_palette: the colours of the original Game Boy's four shades: auto (the model's), dmg, pocket, light,\n"
        << "# grey, classic, color-game (what the Color's boot ROM picks for the game), color-right, color-up-a...\n"
        << "# (the ones a Color gives by a pad direction held at start), sgb-1a to sgb-4h or custom (gb_custom).\n"
        << "gb_palette = " << plumnin::gb::paletteIni(gbPalette) << "\n"
        << "# gb_custom: the four colours of gb_palette = custom, lightest first, as #RRGGBB.\n"
        << "gb_custom = " << hexColours(gbCustom) << "\n"
        << "# fm_master_system: yes, the Master System FM unit outside Japan too.\n"
        << "fm_master_system = " << flag(smsFm) << "\n"
        << "# virtualboy_stereo: how the Virtual Boy's two eyes are shown: anaglyph (red and cyan), left or right.\n"
        << "virtualboy_stereo = "
        << (vbStereo == plumvb::Stereo::LeftEye ? "left" : vbStereo == plumvb::Stereo::RightEye ? "right" : "anaglyph") << "\n"
        << "# vectrex_overlay: yes, each Vectrex game's overlay over the screen (its .png, beside it or in overlays).\n"
        << "vectrex_overlay = " << flag(vectrexOverlay) << "\n"
        << "# overclock: the console's processor speed in percent, from 100 (the console's) to 400.\n"
        << "# It removes slowdown in some games; a few may run too fast or fail.\n"
        << "overclock = " << overclock << "\n"
        << "# neogeo_dip_setting, neogeo_free_play: the arcade board's (MVS) DIP switches: the setting mode, which opens the\n"
        << "# BIOS's menu (difficulty, blood, continues...; the test button, R on the pad, does the same), and free play.\n"
        << "neogeo_dip_setting = " << flag(neoGeoDipSetting) << "\n"
        << "neogeo_free_play = " << flag(neoGeoFreePlay) << "\n";
}

void Settings::writeAfterLibrary(std::ostream& out) const {
    out << "\n[bios]\n"
        << "# The Mega CD BIOS for each region, the PC Engine CD's System Card, the Lynx's boot ROM, the Neo\n"
        << "# Geo's BIOS set, MAME's neogeo.zip, the Game Boy Advance's BIOS, the ColecoVision's, the Atari 5200's and the Vectrex's (they do not\n"
        << "# come with plumemu;\n"
        << "# empty neogeo: the one beside each game). neogeo_bios: aes (a home console's), mvs (an arcade\n"
        << "# board's: coins) or unibios.\n";
    for (int i = 0; i < 3; ++i) out << kBiosKeys[i] << " = " << cdBios[static_cast<size_t>(i)] << "\n";
    out << "pcengine_system_card = " << pceSystemCard << "\n";
    out << "lynx_boot = " << lynxBoot << "\n";
    out << "neogeo = " << neoGeoBios << "\n";
    out << "neogeo_bios = "
        << (neoGeoBiosKind == plumneo::BiosKind::Mvs ? "mvs" : neoGeoBiosKind == plumneo::BiosKind::Unibios ? "unibios" : "aes") << "\n";
    out << "gba_bios = " << gbaBios << "\n";
    out << "coleco_bios = " << colecoBios << "\n";
    out << "atari5200_bios = " << atari5200Bios << "\n";
    out << "vectrex_bios = " << vectrexBios << "\n";
}

std::vector<GameOption> soundGameOptions() {
    return {
        {"mode", N_("Sintetizador"), N_("Sonido"), [](const Settings& f, Settings& t) { t.synth = f.synth; }},
        {"soundfont", N_("SoundFont"), N_("Sonido"), [](const Settings& f, Settings& t) { t.soundfont = f.soundfont; }},
        {"chip_mix", N_("Sonido original mezclado"), N_("Sonido"), [](const Settings& f, Settings& t) { t.chipMix = f.chipMix; }},
        {"reverb", N_("Reverb"), N_("Sonido"), [](const Settings& f, Settings& t) { t.reverb = f.reverb; }},
        {"chorus", N_("Chorus"), N_("Sonido"), [](const Settings& f, Settings& t) { t.chorus = f.chorus; }},
        {"effects", N_("Efectos de sonido originales"), N_("Sonido"),
         [](const Settings& f, Settings& t) { t.effectsOriginal = f.effectsOriginal; }},
    };
}

std::vector<GameOption> consoleGameOptions() {
    return {
        {"region", N_("Región"), N_("Consola"), [](const Settings& f, Settings& t) { t.region = f.region; }},
        {"pads", N_("Puertos de mando"), N_("Consola"), [](const Settings& f, Settings& t) { t.ports = f.ports; }},
        // Only a Game Boy game's window shows them.
        {"gb_model", N_("Game Boy: modelo"), N_("Consola"), [](const Settings& f, Settings& t) { t.gbModel = f.gbModel; }},
        {"gb_palette", N_("Game Boy: colores de la pantalla"), N_("Consola"), [](const Settings& f, Settings& t) {
             t.gbPalette = f.gbPalette;
             t.gbCustom = f.gbCustom;
         }},
        {"overclock", N_("Overclock"), N_("Consola"), [](const Settings& f, Settings& t) { t.overclock = f.overclock; }},
        // Only a Neo Geo game's window shows it: whether it runs on the home console or the arcade board.
        {"neogeo_bios", N_("Neo Geo: AES o MVS"), N_("Consola"),
         [](const Settings& f, Settings& t) { t.neoGeoBiosKind = f.neoGeoBiosKind; }},
        {"neogeo_dip_setting", N_("Neo Geo: modo de ajustes (DIP 1, menú de la BIOS)"), N_("Consola"),
         [](const Settings& f, Settings& t) { t.neoGeoDipSetting = f.neoGeoDipSetting; }},
        {"neogeo_free_play", N_("Neo Geo: juego gratis (DIP 7)"), N_("Consola"),
         [](const Settings& f, Settings& t) { t.neoGeoFreePlay = f.neoGeoFreePlay; }},
    };
}

}  // namespace plumemu
