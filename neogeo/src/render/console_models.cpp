// The Neo Geo's models for the library's 3D view: the AES and its cartridge, built from
// simple shapes like the other cores' (the shape builder is the Atari core's).
#include "console_models.h"

#include "render/model_builder.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace plumneo {

namespace {

using plum::model::Builder;
using plum::model::Colour;
using plum::model::kPi;

constexpr Colour kBlack{0.05f, 0.05f, 0.055f};
constexpr Colour kRib{0.03f, 0.03f, 0.035f};
constexpr Colour kHole{0.008f, 0.008f, 0.01f};
constexpr Colour kGroove{0.02f, 0.02f, 0.024f};
constexpr Colour kGold{0.62f, 0.5f, 0.22f};
constexpr Colour kRed{0.55f, 0.07f, 0.06f};
constexpr Colour kBlue{0.1f, 0.2f, 0.55f};
constexpr Colour kCart{0.07f, 0.07f, 0.075f};

float mm(float v) { return v / 135.0f; }

// A Neo Geo AES: a wide black slab whose top steps up to a raised back deck with the
// cartridge slot in its middle; the power and reset switches at the left of the deck,
// the gold "NEO-GEO" band across the front and the two joystick ports below it.
void aes(Builder& b) {
    using L = ConsoleLayout;
    const float w = L::kWidth, hd = L::kDepth / 2, h = L::kHeight;
    const float deckZ = mm(30);  // where the deck begins, from the middle towards the front
    b.prismX(-w / 2, w / 2, {{-hd, 0}, {hd, 0}, {hd, mm(38)}, {hd - mm(8), mm(44)}, {deckZ + mm(6), mm(46)}, {deckZ, h}, {-hd, h}}, kBlack);
    // Grooves across the front slope.
    for (int i = 0; i < 6; ++i) {
        const float z = hd - mm(14) - mm(12) * static_cast<float>(i);
        b.top(0, z, mm(44) + mm(0.3f) * static_cast<float>(i), w - mm(60), mm(2.5f), mm(1), 0.0012f, kRib);
    }
    // The band on the front, the joystick ports under it.
    b.front(0, mm(30), hd, w - mm(40), mm(6), mm(1), mm(0.4f), kGold);
    b.front(mm(-60), mm(30), hd + mm(0.4f), mm(40), mm(3), mm(0.5f), mm(0.2f), kRed);
    b.front(mm(-12), mm(30), hd + mm(0.4f), mm(40), mm(3), mm(0.5f), mm(0.2f), kBlue);
    for (const float x : {mm(-100), mm(100)}) b.front(x, mm(14), hd, mm(38), mm(12), mm(4), 0.0012f, kHole);
    // The slot: a raised surround on the deck, the opening and its doors.
    b.top(L::kSlot[0], L::kSlot[2], h, mm(206), mm(40), mm(4), mm(3), kBlack);
    b.top(L::kSlot[0], L::kSlot[2], h + mm(3), mm(196), mm(30), mm(2), 0.0008f, kHole);
    // Power and reset at the left of the deck, the light beside them.
    b.top(mm(-135), L::kSlot[2] - mm(4), h, mm(18), mm(26), mm(3), mm(4), kGroove);
    b.top(mm(-135), L::kSlot[2] + mm(28), h, mm(10), mm(10), mm(2), mm(3), kRed);
    b.top(L::kLed[0], L::kLed[2], h, mm(4), mm(4), mm(2), mm(1), kRed);
}

}  // namespace

CartridgeShape cartridgeShape() {
    // 188 x 132 x 26 mm: the largest cartridges of their time. The label on the front of
    // the upper part; about half of it goes into the slot.
    return {mm(188), mm(132), mm(26), mm(168), mm(78), mm(18), mm(62), mm(196)};
}

void buildCartridgeModel(std::vector<float>& out) {
    Builder b(out);
    const CartridgeShape c = cartridgeShape();
    const float t = c.d / 2, hw = c.w / 2, hh = c.h / 2;
    b.slab(-hw, -hh, hw, hh, -t, t, kCart);
    // The grip ridges at its top, the contacts' edge and the label's frame.
    for (int i = 0; i < 3; ++i) b.slab(-hw + mm(10), hh - mm(4) - mm(5) * static_cast<float>(i), hw - mm(10), hh - mm(2.5f) - mm(5) * static_cast<float>(i), t, t + mm(0.6f), kRib);
    b.slab(-hw + mm(12), -hh - mm(0.05f), hw - mm(12), -hh + mm(1.5f), -t + mm(2), t - mm(2), kHole);
    const float e = mm(1);
    b.slab(-c.labelW / 2 - e, c.labelY - c.labelH / 2 - e, c.labelW / 2 + e, c.labelY + c.labelH / 2 + e, t, t + mm(0.1f), kGroove);
}

void buildConsoleModel(ConsoleModel model, std::vector<float>& out) {
    Builder b(out);
    if (model == ConsoleModel::Aes) aes(b);
}

}  // namespace plumneo
