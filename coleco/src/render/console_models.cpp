#include "console_models.h"

#include "render/model_builder.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace plumcv {

namespace {

using plum::model::Builder;
using plum::model::Colour;
using plum::model::kPi;

// The plastics and the rest, as their real colours look under the scene's light.
constexpr Colour kBody{0.07f, 0.07f, 0.08f};
constexpr Colour kBodyShade{0.11f, 0.11f, 0.12f};
constexpr Colour kRibs{0.04f, 0.04f, 0.045f};
constexpr Colour kSilver{0.6f, 0.61f, 0.64f};
constexpr Colour kKey{0.55f, 0.56f, 0.58f};
constexpr Colour kStick{0.05f, 0.05f, 0.06f};
constexpr Colour kFire{0.5f, 0.1f, 0.1f};
constexpr Colour kHole{0.008f, 0.008f, 0.01f};
constexpr Colour kGroove{0.02f, 0.02f, 0.024f};
constexpr Colour kCart{0.06f, 0.06f, 0.07f};

float mm(float v) { return v / 135.0f; }

// The ColecoVision: a low black slab with a ribbed deck; the cartridge's slot on the right
// of the deck, behind it the two controllers in their recess, each with its stick, its two
// fire buttons and its keypad; the power switch and the reset button at the front left.
void colecoVision(Builder& b) {
    using L = ConsoleLayout;
    const float w = L::kWidth, d = L::kDepth, h = L::kHeight;
    b.loft(0, 0, w, d, mm(10), {{0, mm(2)}, {mm(3), 0}, {h - mm(4), 0}, {h, mm(5)}}, kBody, true);
    // The ribs across the left of the deck.
    for (int i = 0; i < 9; ++i)
        b.top(-w / 2 + mm(70), -d / 2 + mm(40) + mm(16) * static_cast<float>(i), h, mm(110), mm(6), mm(1), 0.002f, kRibs);
    // The controllers' recess and the two controllers, flat in it, their keypads up.
    const float cz = L::kSlot[2] - mm(70);
    b.top(mm(70), cz, h, mm(170), mm(85), mm(4), 0.0008f, kHole);
    for (int i = 0; i < 2; ++i) {
        const float x = mm(25) + mm(85) * static_cast<float>(i);
        b.top(x, cz, h - mm(3), mm(70), mm(75), mm(6), mm(4), kBodyShade);
        b.top(x, cz - mm(22), h + mm(1), mm(20), mm(20), mm(10), mm(4), kStick);
        b.top(x - mm(30), cz - mm(5), h - mm(1), mm(6), mm(14), mm(2), mm(2), kFire);
        b.top(x + mm(30), cz - mm(5), h - mm(1), mm(6), mm(14), mm(2), mm(2), kFire);
        for (int r = 0; r < 4; ++r)
            for (int k = 0; k < 3; ++k)
                b.top(x - mm(12) + mm(12) * static_cast<float>(k), cz + mm(5) + mm(7) * static_cast<float>(r), h + mm(1), mm(9),
                      mm(5), mm(1), mm(1), kKey);
    }
    // The slot: a silver frame on the deck, its mouth dark.
    b.top(L::kSlot[0], L::kSlot[2], h, mm(118), mm(26), mm(3), 0.003f, kSilver);
    b.top(L::kSlot[0], L::kSlot[2], h + 0.003f, mm(104), mm(17), mm(1), 0.0008f, kHole);
    // The power switch and the reset button, at the front left; the vents along the front.
    b.top(-w / 2 + mm(40), d / 2 - mm(30), h, mm(22), mm(10), mm(2), 0.004f, kSilver);
    b.top(-w / 2 + mm(80), d / 2 - mm(30), h, mm(14), mm(10), mm(2), 0.004f, kFire);
    for (int i = 0; i < 12; ++i)
        b.front(-w / 2 + mm(140) + mm(12) * static_cast<float>(i), h / 2, d / 2, mm(6), mm(30), mm(1), 0.001f, kGroove);
}

}  // namespace

CartridgeShape cartridgeShape() {
    // 100 x 80 x 16 mm, its label over most of its front; all but 25 mm of it goes in.
    return {mm(100), mm(80), mm(16), mm(84), mm(48), mm(4), mm(55), mm(104)};
}

void buildCartridgeModel(std::vector<float>& out) {
    Builder b(out);
    const CartridgeShape c = cartridgeShape();
    const float t = c.d / 2, hw = c.w / 2, hh = c.h / 2, r = mm(3);
    b.prismZ(-t, t, {{-hw, -hh}, {hw, -hh}, {hw, hh - r}, {hw - r, hh}, {-hw + r, hh}, {-hw, hh - r}}, kCart);
    // A ridge along the top to pull it out by, and the contacts' opening along the bottom.
    b.slab(-hw + mm(6), hh - mm(8), hw - mm(6), hh - mm(6), t, t + mm(0.6f), kGroove);
    b.slab(-hw + mm(6), -hh - mm(0.05f), hw - mm(6), -hh + mm(1.5f), -t + mm(2), t - mm(2), kHole);
    const float e = mm(1);
    b.slab(-c.labelW / 2 - e, c.labelY - c.labelH / 2 - e, c.labelW / 2 + e, c.labelY + c.labelH / 2 + e, t, t + mm(0.1f), kGroove);
}

void buildConsoleModel(ConsoleModel, std::vector<float>& out) {
    Builder b(out);
    colecoVision(b);
}

}  // namespace plumcv
