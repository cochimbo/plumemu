#pragma once

#include <vector>

namespace plumngp {

// The consoles the library's 3D view puts the cartridges into, with 13.5 cm (the width of a
// Mega Drive case, as in the other cores) as 1. Each stands on its bottom edge, held
// horizontally, with the middle of its footprint at the origin and its screen towards +z.
// Built-in models, simple shapes of the right size, like the other cores' when their glTF
// model is missing.
enum class ConsoleModel {
    NeoGeoPocket,       // the first, black and white (NEOP10): 125 x 80 x 30 mm, dark grey
    NeoGeoPocketColor,  // its colour successor (NEOP-S): 130 x 80 x 30 mm, platinum silver
    Count
};

// Where things are on each, for placing the cartridge and the picture.
struct ConsoleLayout {
    static constexpr float kHeight = 80.0f / 135.0f, kDepth = 30.0f / 135.0f;
    static constexpr float kNgpWidth = 125.0f / 135.0f, kNgpcWidth = 130.0f / 135.0f;
    // The screen's middle and size on the front (x, y, w, h); the front is at kDepth / 2.
    static constexpr float kScreen[4] = {-3.0f / 135.0f, 47.0f / 135.0f, 40.0f / 135.0f, 38.0f / 135.0f};
    // The cartridge's slot: a recess in the back, open at the top, at (x, y, z) its mouth's
    // middle; a cartridge goes in from above, its label to the back, flush with it.
    static constexpr float kSlot[3] = {0.0f, 80.0f / 135.0f, -15.0f / 135.0f + 4.0f / 135.0f};
    // The power light, on the front.
    static constexpr float kLed[3] = {46.0f / 135.0f, 66.0f / 135.0f, 15.0f / 135.0f};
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
// Neo Geo Pocket Color game's, of clear plastic, else a black and white one's, black.
void buildCartridgeModel(bool color, std::vector<float>& out);

}  // namespace plumngp
