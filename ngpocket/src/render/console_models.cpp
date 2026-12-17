#include "console_models.h"

#include "render/model_builder.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace plumngp {

namespace {

using plum::model::Builder;
using plum::model::Colour;
using plum::model::kPi;

// The plastics and the rest, as their real colours look under the scene's light.
constexpr Colour kCarbon{0.16f, 0.16f, 0.18f};
constexpr Colour kCarbonShade{0.11f, 0.11f, 0.12f};
constexpr Colour kSilver{0.66f, 0.67f, 0.7f};
constexpr Colour kSilverShade{0.5f, 0.51f, 0.54f};
constexpr Colour kBezel{0.08f, 0.08f, 0.1f};
constexpr Colour kStick{0.2f, 0.2f, 0.22f};
constexpr Colour kButton{0.12f, 0.12f, 0.14f};
constexpr Colour kOption{0.72f, 0.2f, 0.2f};
constexpr Colour kHole{0.008f, 0.008f, 0.01f};
constexpr Colour kGroove{0.02f, 0.02f, 0.024f};
constexpr Colour kCartBlack{0.07f, 0.07f, 0.08f};
constexpr Colour kCartClear{0.3f, 0.32f, 0.36f};

float mm(float v) { return v / 135.0f; }

// A Neo Geo Pocket held horizontally: a rounded slab, the screen in a dark bezel in the
// middle, the clicking stick on the left, A and B on the right with Option above them, the
// power switch on the top and the cartridge in a recess at the back.
void neoGeoPocket(Builder& b, bool color) {
    using L = ConsoleLayout;
    const float w = color ? L::kNgpcWidth : L::kNgpWidth, h = L::kHeight, d = L::kDepth;
    const Colour body = color ? kSilver : kCarbon, shade = color ? kSilverShade : kCarbonShade;
    const float* sc = L::kScreen;
    // The body, standing on its bottom edge: a loft upwards with its corners rounded as seen
    // from the front, made in the front's frame (its y the world's z).
    b.frame(0, h / 2, 0, true);
    b.loft(0, 0, w, h, mm(22), {{-d / 2, 0.008f}, {-d / 2 + 0.008f, 0}, {d / 2 - 0.01f, 0}, {d / 2, 0.01f}}, body, true, 10);
    b.frame(0, 0, 0, false);
    const float f = d / 2;
    // The screen's bezel, the screen and the logo's strip under it.
    b.front(sc[0], sc[1], f, sc[2] + mm(16), sc[3] + mm(14), mm(5), 0.002f, kBezel);
    b.front(sc[0], sc[1], f, sc[2], sc[3], mm(1), 0.0025f, kGroove);
    b.front(sc[0], sc[1] - sc[3] / 2 - mm(4), f, mm(24), mm(2), mm(1), 0.0026f, shade);
    // The stick, on the left: a round base and its cap.
    const float cx = -w / 2 + mm(20), cy = mm(42);
    b.front(cx, cy, f, mm(18), mm(18), mm(9), 0.002f, shade);
    b.front(cx, cy, f, mm(12), mm(12), mm(6), 0.007f, kStick);
    // A and B, on the right, B higher; Option above them.
    const float ax = w / 2 - mm(16);
    b.front(ax - mm(10), mm(36), f, mm(10), mm(10), mm(5), 0.005f, kButton);
    b.front(ax, mm(44), f, mm(10), mm(10), mm(5), 0.005f, kButton);
    b.front(ax - mm(2), mm(62), f, mm(6), mm(3), mm(1.5f), 0.003f, kOption);
    // The speaker's holes, under the buttons.
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 3; ++j)
            b.front(ax - mm(9) + mm(3) * static_cast<float>(i), mm(14) + mm(3) * static_cast<float>(j), f, mm(1.4f), mm(1.4f), mm(0.7f),
                    0.001f, kGroove);
    // The power switch on the top, at the right.
    b.top(w / 2 - mm(22), 0, h, mm(12), mm(6), mm(1.5f), 0.003f, shade);
    // The cartridge's recess, at the back, open at the top.
    b.slab(L::kSlot[0] - mm(26), mm(30), L::kSlot[0] + mm(26), h - 0.0005f, -d / 2 - 0.0008f, -d / 2 + 0.0005f, shade);
    b.top(L::kSlot[0], L::kSlot[2], h, mm(50), mm(9), mm(1), 0.0008f, kHole);
}

}  // namespace

CartridgeShape cartridgeShape() {
    // 45 x 40 x 7.5 mm, its label over most of its back (its +z here); all but 6 mm of it
    // goes into the console.
    return {mm(45), mm(40), mm(7.5f), mm(38), mm(26), mm(-3), mm(34), mm(50)};
}

void buildCartridgeModel(bool color, std::vector<float>& out) {
    Builder b(out);
    const CartridgeShape c = cartridgeShape();
    const float t = c.d / 2, hw = c.w / 2, hh = c.h / 2, r = mm(4);
    const Colour shell = color ? kCartClear : kCartBlack;
    // The body, its top corners rounded off, a ridge along the top to pull it out by.
    b.prismZ(-t, t, {{-hw, -hh}, {hw, -hh}, {hw, hh - r}, {hw - r * 0.3f, hh - r * 0.3f}, {hw - r, hh}, {-hw + r, hh},
                     {-hw + r * 0.3f, hh - r * 0.3f}, {-hw, hh - r}}, shell);
    b.slab(-hw + mm(4), hh - mm(5), hw - mm(4), hh - mm(3), t, t + mm(0.4f), kGroove);
    // The contacts' opening along the bottom.
    b.slab(-hw + mm(4), -hh - mm(0.05f), hw - mm(4), -hh + mm(1.5f), -t + mm(1.5f), t - mm(1.5f), kHole);
    // The groove around the label.
    const float e = mm(1);
    b.slab(-c.labelW / 2 - e, c.labelY - c.labelH / 2 - e, c.labelW / 2 + e, c.labelY + c.labelH / 2 + e, t, t + mm(0.1f), kGroove);
}

void buildConsoleModel(ConsoleModel model, std::vector<float>& out) {
    Builder b(out);
    neoGeoPocket(b, model == ConsoleModel::NeoGeoPocketColor);
}

}  // namespace plumngp
