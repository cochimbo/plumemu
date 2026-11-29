#pragma once

#include <vector>

namespace plumcv {

// The console the library's 3D view puts the cartridges into, with 13.5 cm (the width of a
// Mega Drive case, as in the other cores) as 1, the middle of its footprint at the origin
// and its front towards +z. A built-in model, simple shapes of the right size, like the
// other cores' when their glTF model is missing.
enum class ConsoleModel {
    ColecoVision,  // 355 x 210 x 60 mm, black
    Count
};

// Where things are on it, for placing the cartridge.
struct ConsoleLayout {
    static constexpr float kWidth = 355.0f / 135.0f, kDepth = 210.0f / 135.0f, kHeight = 60.0f / 135.0f;
    // The cartridge's slot: its mouth's middle (x, y, z) on the right of the deck, near the
    // front; a cartridge goes in from above, its label to the front.
    static constexpr float kSlot[3] = {95.0f / 135.0f, 63.0f / 135.0f, 55.0f / 135.0f};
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
// towards +z and its contacts down, in the same layout as buildConsoleModel.
void buildCartridgeModel(std::vector<float>& out);

}  // namespace plumcv
