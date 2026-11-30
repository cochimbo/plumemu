#pragma once

#include <vector>

namespace plumatari {

// The consoles the library's 3D view puts the cartridges into, with 13.5 cm (the width of a
// Mega Drive case, as in the other cores) as 1, the middle of the footprint at the origin
// and the front towards +z. A built-in model, simple shapes of the right size, like the
// other cores' when their glTF model is missing.
enum class ConsoleModel {
    Atari2600,  // the four-switch woodgrain one (CX-2600A): 343 x 235 x 83 mm
    Atari7800,  // the ProSystem (CX7800): 290 x 230 x 66 mm
    Lynx,       // the Lynx II, standing on its bottom edge: 235 x 98 x 35 mm
    Atari5200,  // the four-port SuperSystem (CX5200): 381 x 330 x 95 mm
    Count
};

// Where things are on them, for placing the cartridge.
struct ConsoleLayout {
    static constexpr float kWidth = 343.0f / 135.0f, kDepth = 235.0f / 135.0f, kHeight = 83.0f / 135.0f;
    // The cartridge's slot: its mouth's middle (x, y, z) in the middle of the top deck; a
    // cartridge goes in from above, its label to the front.
    static constexpr float kSlot[3] = {0.0f, 83.0f / 135.0f, -45.0f / 135.0f};
};
struct ConsoleLayout7800 {
    static constexpr float kWidth = 290.0f / 135.0f, kDepth = 230.0f / 135.0f, kHeight = 66.0f / 135.0f;
    // The slot in the middle of its top, behind the silver band, its mouth 2 mm over it.
    static constexpr float kSlot[3] = {0.0f, 68.0f / 135.0f, -40.0f / 135.0f};
};

struct ConsoleLayout5200 {
    static constexpr float kWidth = 381.0f / 135.0f, kDepth = 330.0f / 135.0f, kHeight = 95.0f / 135.0f;
    // The slot in the middle of the top, in front of the controllers' compartment, its mouth
    // 3 mm over it.
    static constexpr float kSlot[3] = {0.0f, 98.0f / 135.0f, -10.0f / 135.0f};
};

struct ConsoleLayoutLynx {
    static constexpr float kWidth = 235.0f / 135.0f, kHeight = 98.0f / 135.0f, kDepth = 30.0f / 135.0f;
    // The screen's middle and size on the front (x, y, w, h); the front is at kDepth / 2.
    static constexpr float kScreen[4] = {0.0f, 52.0f / 135.0f, 78.0f / 135.0f, 50.0f / 135.0f};
    // The power light, on the front at the left of the screen.
    static constexpr float kLed[3] = {-58.0f / 135.0f, 78.0f / 135.0f, 15.0f / 135.0f};
    // The cartridge's slot: its mouth's middle on the top of the right grip, at the back; a
    // cartridge goes in from above, its label to the back.
    static constexpr float kSlot[3] = {64.0f / 135.0f, 99.0f / 135.0f, -8.0f / 135.0f};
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
// A 2600 cartridge's, or (`is7800`) a 7800 one's, taller.
CartridgeShape cartridgeShape(bool is7800 = false);
// A 5200 cartridge's: wider than the others, and shorter.
CartridgeShape cartridgeShape5200();
void buildCartridgeModel5200(std::vector<float>& out);
// Appends the cartridge (not its label), centred on the origin with the label's side
// towards +z and its contacts down, in the same layout as buildConsoleModel.
void buildCartridgeModel(std::vector<float>& out, bool is7800 = false);
// A Lynx card: small and flat, a lip along its top.
CartridgeShape lynxCartridgeShape();
void buildLynxCartridgeModel(std::vector<float>& out);

}  // namespace plumatari
