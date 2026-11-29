#pragma once

#include <vector>

namespace plumneo {

// The console the library's 3D view puts the cartridges into, with 13.5 cm (the width of a
// Mega Drive case, as in the other cores) as 1, the middle of the footprint at the origin
// and the front towards +z. A built-in model of simple shapes of the right size.
enum class ConsoleModel {
    Aes,  // the home console: 325 x 237 x 60 mm
    Count
};

struct ConsoleLayout {
    static constexpr float kWidth = 325.0f / 135.0f, kDepth = 237.0f / 135.0f, kHeight = 60.0f / 135.0f;
    // The cartridge's slot: its mouth's middle (x, y, z) on the raised deck at the back; a
    // cartridge goes in from above, its label to the front.
    static constexpr float kSlot[3] = {0.0f, 63.0f / 135.0f, -50.0f / 135.0f};
    // The power light, at the left of the deck.
    static constexpr float kLed[3] = {-112.0f / 135.0f, 60.0f / 135.0f, -30.0f / 135.0f};
};

// Appends the model's triangles: per vertex its position, normal, texture coordinates
// (unused, 0), face (0) and colour, kConsoleVertexFloats floats.
constexpr int kConsoleVertexFloats = 12;
void buildConsoleModel(ConsoleModel model, std::vector<float>& out);

// A cartridge: its size, where its label is on the front (from its middle), how deep it
// goes into the slot and the slot's width, as the other cores measure theirs.
struct CartridgeShape {
    float w, h, d;
    float labelW, labelH, labelY;
    float insert;
    float slotW;
};
CartridgeShape cartridgeShape();
// Appends the cartridge (not its label), centred on the origin with the label's side
// towards +z and its contacts down, in the same layout as buildConsoleModel.
void buildCartridgeModel(std::vector<float>& out);

}  // namespace plumneo
