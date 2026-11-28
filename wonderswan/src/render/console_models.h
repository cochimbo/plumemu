#pragma once

#include <vector>

namespace plumws {

// The consoles the library's 3D view puts the cartridges into, with 13.5 cm (the width of a
// Mega Drive case, as in the other cores) as 1. Each stands on its bottom edge, held
// horizontally, with the middle of its footprint at the origin and its screen towards +z.
// Built-in models, simple shapes of the right size, like the other cores' when their glTF
// model is missing.
enum class ConsoleModel {
    WonderSwan,       // the first, white (SWJ-6900): 121 x 74.3 x 24.3 mm
    WonderSwanColor,  // its colour successor, pearl blue (WSC-001): 128 x 74.3 x 24.3 mm
    Count
};

// Where things are on each, for placing the cartridge and the picture.
struct ConsoleLayout {
    static constexpr float kHeight = 74.3f / 135.0f, kDepth = 24.3f / 135.0f;
    static constexpr float kWsWidth = 121.0f / 135.0f, kWscWidth = 128.0f / 135.0f;
    // The screen's middle and size on the front (x, y, w, h); the front is at kDepth / 2.
    static constexpr float kWsScreen[4] = {4.0f / 135.0f, 40.0f / 135.0f, 52.0f / 135.0f, 34.0f / 135.0f};
    static constexpr float kWscScreen[4] = {4.0f / 135.0f, 40.0f / 135.0f, 57.0f / 135.0f, 37.0f / 135.0f};
    // The cartridge's slot: a recess in the back, open at the top, at (x, y, z) its mouth's
    // middle; a cartridge goes in from above, its label to the back, flush with it.
    static constexpr float kSlot[3] = {18.0f / 135.0f, 74.3f / 135.0f, -12.15f / 135.0f + 4.4f / 135.0f};
    // The power light, on the front.
    static constexpr float kLed[3] = {-40.0f / 135.0f, 62.0f / 135.0f, 12.15f / 135.0f};
};

// Appends the model's triangles: per vertex its position, normal, texture coordinates
// (unused, 0), face (0) and colour, kConsoleVertexFloats floats.
constexpr int kConsoleVertexFloats = 12;
void buildConsoleModel(ConsoleModel model, std::vector<float>& out);

// A cartridge: its size, where its label is on the front (from its middle), how deep it
// goes into the slot and the slot's width, as the other cores measure their cartridges.
struct CartridgeShape {
    float w, h, d;
    float labelW, labelH, labelY;
    float insert;
    float slotW;
};
CartridgeShape cartridgeShape();
// Appends the cartridge (not its label), centred on the origin with the label's side
// towards +z and its contacts down, in the same layout as buildConsoleModel. `color`: a
// WonderSwan Color game's, of clear black plastic, else a WonderSwan one's, grey.
void buildCartridgeModel(bool color, std::vector<float>& out);

}  // namespace plumws
