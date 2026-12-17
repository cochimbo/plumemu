#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace plumnin::gb {

// The Game Boy's models, and what each shows a game's four shades with. The hardware and the
// screen are chosen together (a model) and the screen can be changed on its own (a palette).
enum class Model : uint8_t {
    Auto,   // what the cartridge says: the Color for a Color game, the original Game Boy for the rest
    Dmg,    // the original Game Boy (1989): green screen
    Pocket, // the Game Boy Pocket (1996): grey screen, no green
    Light,  // the Game Boy Light (1998, Japan): the Pocket with a backlight
    Color,  // the Game Boy Color (1998): runs old games with the palettes of its boot ROM
    Sgb,    // the Super Game Boy (1994): a cartridge for the Super Nintendo, with a border and palettes
    Sgb2,   // the Super Game Boy 2 (1998, Japan): the same with the Game Boy's own clock
};
constexpr int kModelCount = 7;

// The name in plumemu.ini ("auto", "dmg", "pocket", "light", "color", "sgb", "sgb2") and the
// label shown (Spanish; the frontend translates it).
const char* modelIni(Model m);
const char* modelLabel(Model m);
bool modelFromIni(const std::string& name, Model* out);

// What the four shades look like: the background's, and each of the two sprite palettes'.
struct Look {
    std::array<uint32_t, 4> bg{}, obj0{}, obj1{};
    void all(const std::array<uint32_t, 4>& c) { bg = obj0 = obj1 = c; }
};

// The screens a game can be shown on, apart from the model's own (Auto).
enum Palette : int {
    PaletteAuto = 0,   // the model's own
    PaletteDmg,        // the original Game Boy's greens
    PalettePocket,     // the Pocket's greys
    PaletteLight,      // the Light's backlight
    PaletteGrey,       // plain greys
    PaletteClassic,    // plumemu's own greens (what it showed before there were models)
    PaletteColorGame,  // the Color's boot ROM's choice for the game (its title decides)
    PaletteColorKey0,  // ... then the 16 it gives when a pad direction (with A or B) is held at start
    PaletteSgb0 = PaletteColorKey0 + 16,  // the Super Game Boy's 32 built-in palettes, 1-A to 4-H
    PaletteCustom = PaletteSgb0 + 32,     // four colours of the player's choice
    PaletteCount
};
const char* paletteIni(int id);
const char* paletteLabel(int id);  // Spanish; the frontend translates it
int paletteFromIni(const std::string& name);  // -1 if it is none

// The player's own four colours, lightest first.
using Shades = std::array<uint32_t, 4>;
constexpr Shades kDefaultCustom = {0xFFF2F2F2, 0xFFA8B8D8, 0xFF506090, 0xFF101830};

// A colour of the Game Boy Color's, 15 bits (0bbbbbgggggrrrrr), as 0xFFRRGGBB.
uint32_t rgb15(uint16_t c);

// What a palette shows for a game on a model: `header` is the cartridge's 0x100-0x14F (the
// Color picks its colours by the title and maker), `custom` the player's colours. `id` is a
// Palette (Auto: the model's own).
Look lookFor(int id, Model model, const uint8_t* header, const Shades& custom);
// The four colours of the Super Game Boy's built-in palette `index` (0-31), lightest first.
Shades sgbBuiltIn(int index);
// The same palette's colour `c` (0-3) as the 15 bits it is stored in.
uint16_t sgbBuiltInWord(int index, int c);
// The built-in palette the Super Game Boy gives a game that has none of its own, from the
// header; 0 (1-A) for the rest.
int sgbDefaultFor(const uint8_t* header);
// What the Color's boot ROM shows an original Game Boy game with: from the header, or with a
// pad direction held (key 1-16 of Palette, 0 for the game's own choice).
Look colorBootLook(const uint8_t* header, int key);

}  // namespace plumnin::gb
