#include "console_models.h"

#include "render/model_builder.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace plumvb {

namespace {

using plum::model::Builder;
using plum::model::Colour;
using plum::model::kPi;

// The plastics and the rest, as their real colours look under the scene's light.
constexpr Colour kBlack{0.05f, 0.05f, 0.055f};
constexpr Colour kBlackShade{0.09f, 0.09f, 0.1f};
constexpr Colour kRed{0.55f, 0.03f, 0.04f};
constexpr Colour kRedDark{0.35f, 0.02f, 0.03f};
constexpr Colour kGrey{0.2f, 0.2f, 0.22f};
constexpr Colour kRubber{0.02f, 0.02f, 0.022f};
constexpr Colour kLens{0.12f, 0.01f, 0.02f};
constexpr Colour kHole{0.008f, 0.008f, 0.01f};
constexpr Colour kGroove{0.02f, 0.02f, 0.024f};
constexpr Colour kCart{0.07f, 0.07f, 0.08f};

float mm(float v) { return v / 135.0f; }

// The Virtual Boy on its stand: two legs from the floor to the unit, the unit's black lower
// shell and its red top, and the visor with its rubber around the two eyepieces, towards the
// viewer. The cartridge goes into the unit from below, at the back.
void virtualBoy(Builder& b) {
    using L = ConsoleLayout;
    const float w = L::kWidth, d = L::kDepth;
    const float y0 = L::kBodyBottom, y1 = L::kHeight;
    // The stand: two legs and their feet.
    for (int i = 0; i < 2; ++i) {
        const float x = (i ? 1.0f : -1.0f) * mm(55);
        b.loft(x, 0, mm(80), mm(30), mm(8), {{0, 0}, {mm(12), 0}}, kGrey, true);
        b.box(x, mm(12), y0 + mm(5), -mm(5), mm(14), mm(14), kGrey);
    }
    b.loft(0, -mm(5), mm(150), mm(40), mm(10), {{y0 - mm(16), 0}, {y0 + mm(2), 0}}, kGrey, true);
    // The unit: its black lower half, the red top, rounded.
    b.loft(0, 0, w, d, mm(30), {{y0, mm(8)}, {y0 + mm(8), 0}, {y0 + mm(50), 0}}, kBlack, true);
    b.loft(0, -mm(5), w - mm(6), d - mm(14), mm(30), {{y0 + mm(50), 0}, {y1 - mm(14), mm(4)}, {y1, mm(26)}}, kRed);
    b.top(0, -mm(10), y1, mm(120), mm(30), mm(10), 0.002f, kRedDark);
    // The visor, towards the viewer: a black hood with its rubber, the two eyepieces inside.
    const float vz = d / 2, vy = y0 + mm(42);
    b.front(0, vy, vz - mm(2), mm(200), mm(62), mm(20), mm(32), kBlackShade);
    b.front(0, vy, vz + mm(30), mm(190), mm(54), mm(18), mm(8), kRubber);
    for (int i = 0; i < 2; ++i) {
        const float x = (i ? 1.0f : -1.0f) * mm(36);
        b.front(x, vy, vz + mm(37), mm(46), mm(34), mm(14), mm(2), kHole);
        b.front(x, vy, vz + mm(34), mm(34), mm(24), mm(10), mm(2), kLens);
    }
    // The cartridge's slot, under the unit at the back.
    b.top(L::kSlot[0], L::kSlot[2], y0 - mm(1), mm(104), mm(16), mm(2), mm(1), kHole);
}

}  // namespace

CartridgeShape cartridgeShape() {
    // 94 x 68 x 10 mm, its label on the front; 30 mm of it goes into the unit.
    return {mm(94), mm(68), mm(10), mm(80), mm(32), -mm(12), mm(30), mm(100)};
}

void buildCartridgeModel(std::vector<float>& out) {
    Builder b(out);
    const CartridgeShape c = cartridgeShape();
    const float t = c.d / 2, hw = c.w / 2, hh = c.h / 2, r = mm(4);
    b.prismZ(-t, t, {{-hw, -hh + r}, {-hw + r, -hh}, {hw - r, -hh}, {hw, -hh + r}, {hw, hh}, {-hw, hh}}, kCart);
    b.slab(-hw + mm(8), hh - mm(1.5f), hw - mm(8), hh + mm(0.05f), -t + mm(2), t - mm(2), kHole);
    const float e = mm(1);
    b.slab(-c.labelW / 2 - e, c.labelY - c.labelH / 2 - e, c.labelW / 2 + e, c.labelY + c.labelH / 2 + e, t, t + mm(0.1f), kGroove);
}

void buildConsoleModel(ConsoleModel, std::vector<float>& out) {
    Builder b(out);
    virtualBoy(b);
}

}  // namespace plumvb
