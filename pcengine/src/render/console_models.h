#pragma once

#include <vector>

namespace plumpce {

// The console the library's 3D view puts the HuCards into, with 13.5 cm (the width of a
// Mega Drive case, as in plumsg and plumnin) as 1. It stands on the floor with the middle of
// its footprint at the origin and its front towards +z. A built-in model, simple shapes of
// the right size, like the other cores' when their glTF model is missing.
enum class ConsoleModel {
    PcEngine,  // the first, white PC Engine (PI-TG001): 140 x 140 x 38 mm
    Count
};

// Where things are on it, for placing the HuCard.
struct ConsoleLayout {
    static constexpr float kWidth = 140.0f / 135.0f, kDepth = 140.0f / 135.0f, kHeight = 38.0f / 135.0f;
    // The middle of the HuCard slot's mouth, on the front; a card goes in lying on its back,
    // its contacts first, and stops with kOut of it still outside.
    static constexpr float kSlot[3] = {0.0f, 22.0f / 135.0f, 70.0f / 135.0f};
    static constexpr float kOut = 14.0f / 135.0f;
};

// Appends the model's triangles: per vertex its position, normal, texture coordinates
// (unused, 0), face (0) and colour, kConsoleVertexFloats floats.
constexpr int kConsoleVertexFloats = 12;
void buildConsoleModel(ConsoleModel model, std::vector<float>& out);

// A HuCard: its size, where its label is on the front (from its middle), how deep it goes
// into the slot and the slot's width, as the other cores measure their cartridges.
struct CartridgeShape {
    float w, h, d;
    float labelW, labelH, labelY;
    float insert;
    float slotW;
};
CartridgeShape hucardShape();
// Appends the HuCard (not its label), centred on the origin with the label's side towards
// +z and its contacts down, in the same layout as buildConsoleModel.
void buildHuCardModel(std::vector<float>& out);

}  // namespace plumpce
