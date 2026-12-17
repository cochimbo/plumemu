#include "console_models.h"

#include "render/model_builder.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace plumvec {

namespace {

using plum::model::Builder;
using plum::model::Colour;
using plum::model::kPi;

// The plastics and the rest, as their real colours look under the scene's light.
constexpr Colour kBlack{0.045f, 0.045f, 0.05f};
constexpr Colour kBlackShade{0.08f, 0.08f, 0.09f};
constexpr Colour kGlass{0.03f, 0.035f, 0.04f};
constexpr Colour kGrey{0.22f, 0.22f, 0.24f};
constexpr Colour kRed{0.5f, 0.05f, 0.05f};
constexpr Colour kHole{0.008f, 0.008f, 0.01f};
constexpr Colour kGroove{0.02f, 0.02f, 0.024f};
constexpr Colour kCart{0.06f, 0.06f, 0.07f};

float mm(float v) { return v / 135.0f; }

// The Vectrex: a black cabinet standing up with its screen in front, the controller resting
// in the hollow under it, the cartridge's slot on top towards the right and the back.
void vectrex(Builder& b) {
    using L = ConsoleLayout;
    const float w = L::kWidth, d = L::kDepth, h = L::kHeight;
    // The base, then the cabinet, which narrows a little towards the top and the back.
    b.loft(0, 0, w, d, mm(14), {{0, mm(4)}, {mm(6), 0}, {mm(70), 0}}, kBlack, true);
    b.loft(0, -mm(4), w, d - mm(8), mm(16), {{mm(70), 0}, {h - mm(40), mm(4)}, {h - mm(8), mm(14)}, {h, mm(30)}}, kBlack);
    // The front: the bezel, the screen (its glass; the shelf lights it) and the knobs' strip.
    const float fz = d / 2 - mm(8);
    b.front(0, L::kScreen[1], fz, L::kScreen[2] + mm(24), L::kScreen[3] + mm(24), mm(14), mm(6), kBlackShade);
    b.front(0, L::kScreen[1], fz + mm(6), L::kScreen[2], L::kScreen[3], mm(10), mm(1), kGlass);
    b.front(0, mm(58), fz, w - mm(30), mm(14), mm(3), mm(3), kGroove);
    // The hollow under the screen, and the controller in it: its stick and four red buttons.
    b.front(0, mm(38), d / 2 - mm(2), w - mm(20), mm(46), mm(6), mm(2), kHole);
    const float cy = mm(16), cz = d / 2 + mm(10);
    b.loft(0, cz, mm(230), mm(70), mm(12), {{cy, mm(3)}, {cy + mm(4), 0}, {cy + mm(34), 0}, {cy + mm(38), mm(4)}}, kBlack, true);
    b.loft(-mm(70), cz, mm(28), mm(28), mm(14), {{cy + mm(38), 0}, {cy + mm(42), mm(2)}}, kGrey);
    b.loft(-mm(70), cz, mm(8), mm(8), mm(4), {{cy + mm(42), 0}, {cy + mm(66), 0}}, kGrey);
    b.loft(-mm(70), cz, mm(14), mm(14), mm(7), {{cy + mm(66), 0}, {cy + mm(72), mm(3)}}, kBlackShade);
    for (int i = 0; i < 4; ++i)
        b.loft(mm(10) + mm(26) * static_cast<float>(i), cz, mm(16), mm(16), mm(8), {{cy + mm(38), 0}, {cy + mm(42), mm(2)}}, kRed);
    // The cartridge's slot.
    b.top(L::kSlot[0], L::kSlot[2], h - mm(1), mm(118), mm(22), mm(2), mm(1), kHole);
}

}  // namespace

CartridgeShape cartridgeShape() {
    // 112 x 76 x 16 mm, its label on the front; 40 mm of it goes into the slot.
    return {mm(112), mm(76), mm(16), mm(96), mm(40), -mm(6), mm(40), mm(118)};
}

void buildCartridgeModel(std::vector<float>& out) {
    Builder b(out);
    const CartridgeShape c = cartridgeShape();
    const float t = c.d / 2, hw = c.w / 2, hh = c.h / 2, r = mm(5);
    b.prismZ(-t, t, {{-hw, -hh}, {hw, -hh}, {hw, hh - r}, {hw - r, hh}, {-hw + r, hh}, {-hw, hh - r}}, kCart);
    const float e = mm(1);
    b.slab(-c.labelW / 2 - e, c.labelY - c.labelH / 2 - e, c.labelW / 2 + e, c.labelY + c.labelH / 2 + e, t, t + mm(0.1f), kGroove);
}

void buildConsoleModel(ConsoleModel, std::vector<float>& out) {
    Builder b(out);
    vectrex(b);
}

}  // namespace plumvec
