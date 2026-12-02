#pragma once

#include <vector>

namespace plumvec {

// The console the library's 3D view puts the cartridges into, with 13.5 cm (the width of a
// Mega Drive case, as in the other cores) as 1, the middle of its footprint at the origin
// and its front towards +z. A built-in model, simple shapes of the right size, like the
// other cores' when their glTF model is missing.
enum class ConsoleModel {
    Vectrex,  // 241 x 311 x 400 mm, black, its screen standing up in front
    Count
};

// Where things are on it, for placing the cartridge and lighting the screen.
struct ConsoleLayout {
    static constexpr float kWidth = 241.0f / 135.0f, kDepth = 311.0f / 135.0f, kHeight = 400.0f / 135.0f;
    // The screen: its middle (x, y) on the front and its size (4 wide by 5 high).
    static constexpr float kScreen[4] = {0.0f, 250.0f / 135.0f, 180.0f / 135.0f, 225.0f / 135.0f};
    // The cartridge's slot (the real one is on its right side; here it takes it from above,
    // as the shelf puts every cartridge in).
    static constexpr float kSlot[3] = {50.0f / 135.0f, 400.0f / 135.0f, -60.0f / 135.0f};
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

}  // namespace plumvec
