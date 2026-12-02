#pragma once

#include <vector>

namespace plumvb {

// The console the library's 3D view puts the cartridges into, with 13.5 cm (the width of a
// Mega Drive case, as in the other cores) as 1, the middle of its footprint at the origin
// and its front towards +z. A built-in model, simple shapes of the right size, like the
// other cores' when their glTF model is missing.
enum class ConsoleModel {
    VirtualBoy,  // 254 x 220 x 270 mm on its stand, red and black
    Count
};

// Where things are on it, for placing the cartridge.
struct ConsoleLayout {
    static constexpr float kWidth = 254.0f / 135.0f, kDepth = 110.0f / 135.0f, kHeight = 270.0f / 135.0f;
    // Where the unit starts above the floor, on its stand.
    static constexpr float kBodyBottom = 160.0f / 135.0f;
    // The cartridge's slot: under the unit, at the back. A cartridge goes into it upwards,
    // its label to the front: kSlot's y is where its bottom edge would be if it went in from
    // above as the other consoles' do (so that it hangs below the unit).
    static constexpr float kSlot[3] = {0.0f, (160.0f - 68.0f + 2 * 30.0f) / 135.0f, -30.0f / 135.0f};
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

}  // namespace plumvb
