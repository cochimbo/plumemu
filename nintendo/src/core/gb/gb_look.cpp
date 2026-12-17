#include "gb_look.h"

#include <cstring>

#include "core/i18n.h"

// The Color's boot ROM's palettes and the Super Game Boy's are the console's own data, as
// SameBoy (MIT, https://github.com/LIJI32/SameBoy) has them from the boot ROMs and the Super
// Game Boy's firmware: the checksum of a game's title picks one of 55 combinations of three
// of 32 palettes.

namespace plumnin::gb {

namespace {

#include "gb_look_data.inc"

constexpr const char* kModelIni[kModelCount] = {"auto", "dmg", "pocket", "light", "color", "sgb", "sgb2"};
constexpr const char* kModelLabel[kModelCount] = {N_("Automático (el del cartucho)"), "Game Boy original (DMG)",
                                                  "Game Boy Pocket", "Game Boy Light", "Game Boy Color",
                                                  "Super Game Boy", "Super Game Boy 2"};

struct Named {
    const char* ini;
    const char* label;
};
constexpr Named kNames[PaletteSgb0] = {
    {"auto", N_("Automática (la del modelo)")},
    {"dmg", N_("Game Boy original (verde)")},
    {"pocket", N_("Game Boy Pocket (gris)")},
    {"light", N_("Game Boy Light (retroiluminada)")},
    {"grey", N_("Grises")},
    {"classic", N_("Verde clásica de plumemu")},
    {"color-game", N_("Game Boy Color: la del juego")},
    {"color-right", "Game Boy Color: →"},
    {"color-left", "Game Boy Color: ←"},
    {"color-up", "Game Boy Color: ↑"},
    {"color-down", "Game Boy Color: ↓"},
    {"color-right-a", "Game Boy Color: → + A"},
    {"color-left-a", "Game Boy Color: ← + A"},
    {"color-up-a", "Game Boy Color: ↑ + A"},
    {"color-down-a", "Game Boy Color: ↓ + A"},
    {"color-right-b", "Game Boy Color: → + B"},
    {"color-left-b", "Game Boy Color: ← + B"},
    {"color-up-b", "Game Boy Color: ↑ + B"},
    {"color-down-b", "Game Boy Color: ↓ + B"},
    {"color-right-ab", "Game Boy Color: → + A + B (CGA)"},
    {"color-left-ab", "Game Boy Color: ← + A + B (DMG LCD)"},
    {"color-up-ab", "Game Boy Color: ↑ + A + B"},
    {"color-down-ab", "Game Boy Color: ↓ + A + B"},
};

Shades fromWords(const uint16_t* w) { return {rgb15(w[0]), rgb15(w[1]), rgb15(w[2]), rgb15(w[3])}; }

}  // namespace

const char* modelIni(Model m) { return kModelIni[static_cast<int>(m) % kModelCount]; }
const char* modelLabel(Model m) { return kModelLabel[static_cast<int>(m) % kModelCount]; }

bool modelFromIni(const std::string& name, Model* out) {
    for (int i = 0; i < kModelCount; ++i)
        if (name == kModelIni[i]) {
            *out = static_cast<Model>(i);
            return true;
        }
    return false;
}

uint32_t rgb15(uint16_t c) {
    auto ch = [](int v) { return static_cast<uint32_t>(v << 3 | v >> 2); };
    return 0xFF000000u | ch(c & 31) << 16 | ch((c >> 5) & 31) << 8 | ch((c >> 10) & 31);
}

const char* paletteIni(int id) {
    static std::string name;
    if (id >= 0 && id < PaletteSgb0) return kNames[id].ini;
    if (id >= PaletteSgb0 && id < PaletteCustom) {
        const int i = id - PaletteSgb0;
        name = std::string("sgb-") + static_cast<char>('1' + i / 8) + static_cast<char>('a' + i % 8);
        return name.c_str();
    }
    return "custom";
}

const char* paletteLabel(int id) {
    static std::string label;
    if (id >= 0 && id < PaletteSgb0) return kNames[id].label;
    if (id >= PaletteSgb0 && id < PaletteCustom) {
        const int i = id - PaletteSgb0;
        label = std::string("Super Game Boy ") + static_cast<char>('1' + i / 8) + "-" + static_cast<char>('A' + i % 8);
        return label.c_str();
    }
    return N_("Colores propios");
}

int paletteFromIni(const std::string& name) {
    for (int i = 0; i < PaletteCount; ++i)
        if (name == paletteIni(i)) return i;
    return -1;
}

uint16_t sgbBuiltInWord(int index, int c) { return kSgbPalettes[(index & 31) * 4 + (c & 3)]; }

Shades sgbBuiltIn(int index) { return fromWords(&kSgbPalettes[(index & 31) * 4]); }

int sgbDefaultFor(const uint8_t* header) {
    // A game with its own palettes (the Super Game Boy's flag, 0x146 = 3 and old maker 0x33) sends them.
    if (header[0x46] == 3 && header[0x4B] == 0x33) return 0;
    for (const auto& a : kSgbAssignments)
        if (std::memcmp(a.title, header + 0x34, 16) == 0) return a.palette - 1;
    return 0;
}

Look colorBootLook(const uint8_t* header, int key) {
    int combination = 0;
    if (key > 0 && key <= 16) {
        combination = kCgbKeyCombinations[key - 1];
    } else {
        // Only Nintendo's own games (and a few more from its maker code) are known to the boot ROM.
        const uint8_t old = header[0x4B];
        const bool nintendo = old == 1 || (old == 0x33 && header[0x44] == '0' && header[0x45] == '1');
        if (nintendo) {
            uint8_t sum = 0;
            for (int i = 0; i < 16; ++i) sum = static_cast<uint8_t>(sum + header[0x34 + i]);
            const int n = static_cast<int>(sizeof kCgbChecksums);
            for (int i = 0; i < n; ++i) {
                if (kCgbChecksums[i] != sum) continue;
                // The later ones share a checksum with another game: the title's 4th letter tells them apart.
                if (i >= kCgbFirstDuplicate && kCgbFourthLetters[i - kCgbFirstDuplicate] != static_cast<char>(header[0x37]))
                    continue;
                combination = kCgbChecksumPalette[i];
                break;
            }
        }
    }
    const uint8_t* c = kCgbCombinations[combination];
    Look look;
    look.obj0 = fromWords(&kCgbColours[c[0]]);
    look.obj1 = fromWords(&kCgbColours[c[1]]);
    look.bg = fromWords(&kCgbColours[c[2]]);
    return look;
}

Look lookFor(int id, Model model, const uint8_t* header, const Shades& custom) {
    Look look;
    if (id == PaletteAuto) {
        switch (model) {
            case Model::Dmg: id = PaletteDmg; break;
            case Model::Pocket: id = PalettePocket; break;
            case Model::Light: id = PaletteLight; break;
            case Model::Color: id = PaletteColorGame; break;
            case Model::Sgb:
            case Model::Sgb2: id = PaletteSgb0 + sgbDefaultFor(header); break;
            default: id = PaletteClassic; break;
        }
    }
    switch (id) {
        case PaletteDmg: look.all({0xFF9BBC0F, 0xFF8BAC0F, 0xFF306230, 0xFF0F380F}); break;
        case PalettePocket: look.all({0xFFC4CFA1, 0xFF8B956D, 0xFF4D533C, 0xFF1F1F1F}); break;
        case PaletteLight: look.all({0xFFC8F2E0, 0xFF7ACBB0, 0xFF3B7F73, 0xFF123A3A}); break;
        case PaletteGrey: look.all({0xFFFFFFFF, 0xFFAAAAAA, 0xFF555555, 0xFF000000}); break;
        case PaletteCustom: look.all(custom); break;
        case PaletteColorGame: return colorBootLook(header, 0);
        default:
            if (id >= PaletteColorKey0 && id < PaletteSgb0) return colorBootLook(header, id - PaletteColorKey0 + 1);
            if (id >= PaletteSgb0 && id < PaletteCustom) look.all(sgbBuiltIn(id - PaletteSgb0));
            else look.all({0xFFE0F8D0, 0xFF88C070, 0xFF346856, 0xFF081820});  // PaletteClassic
            break;
    }
    return look;
}

}  // namespace plumnin::gb
