#include "console_models.h"

#include "render/model_builder.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace plummsx {

namespace {

using plum::model::Builder;
using plum::model::Colour;
using plum::model::kPi;

// The plastics and the rest, as their real colours look under the scene's light.
constexpr Colour kBody{0.08f, 0.08f, 0.09f};
constexpr Colour kBodyShade{0.13f, 0.13f, 0.14f};
constexpr Colour kKey{0.16f, 0.16f, 0.18f};
constexpr Colour kKeyGrey{0.45f, 0.46f, 0.48f};
constexpr Colour kKeyRed{0.55f, 0.12f, 0.1f};
constexpr Colour kLed{0.1f, 0.4f, 0.12f};
constexpr Colour kHole{0.008f, 0.008f, 0.01f};
constexpr Colour kGroove{0.02f, 0.02f, 0.024f};
constexpr Colour kCart{0.07f, 0.07f, 0.08f};

float mm(float v) { return v / 135.0f; }

// An MSX computer, as most were made: the keyboard in a black wedge, the cartridge's slot
// on the deck behind the keys, the cursor keys at the right and the function keys, in
// grey, above the rest. The MSX2 is the same shape, a little deeper.
void msx(Builder& b, bool msx2) {
    using L = ConsoleLayout;
    const float w = L::kWidth, d = msx2 ? L::kMsx2Depth : L::kDepth, h = L::kHeight;
    b.loft(0, 0, w, d, mm(8), {{0, mm(2)}, {mm(3), 0}, {h - mm(3), 0}, {h, mm(4)}}, kBody, true);
    // The keyboard's sloping face, from the front edge up to the deck.
    const float kz0 = d / 2 - mm(15), kz1 = kz0 - mm(110);
    b.prismX(-w / 2 + mm(10), w / 2 - mm(10), {{kz0, h}, {kz1, h}, {kz1, h + mm(6)}, {kz0, h + mm(1)}}, kBodyShade);
    // The keys: five rows of the main block, the function keys above them, the cursor keys
    // apart on the right, the space bar.
    const float step = mm(17), keyW = mm(14);
    auto key = [&](float x, int row, float kw, Colour c) {
        const float z = kz0 - mm(12) - step * static_cast<float>(row);
        const float y = h + mm(1) + mm(5) * (kz0 - z) / (kz0 - kz1);
        b.top(x, z, y, kw, mm(13), mm(1.5f), mm(4), c);
    };
    const float left = -w / 2 + mm(30);
    for (int row = 1; row <= 4; ++row)
        for (int k = 0; k < 14; ++k) key(left + step * static_cast<float>(k) + mm(4) * static_cast<float>(row % 2), row, keyW, kKey);
    key(left + step * 6.5f, 0, mm(120), kKey);  // the space bar
    for (int k = 0; k < 5; ++k) key(left + mm(10) + step * 1.2f * static_cast<float>(k), 5, mm(18), kKeyGrey);
    key(left + step * 7.5f, 5, mm(14), kKeyRed);  // STOP
    const float cx = w / 2 - mm(60);
    key(cx, 2, keyW, kKeyGrey);
    key(cx - step, 1, keyW, kKeyGrey);
    key(cx + step, 1, keyW, kKeyGrey);
    key(cx, 0, keyW, kKeyGrey);
    // The slot on the deck behind the keys, its mouth dark, and the power light.
    b.top(L::kSlot[0], L::kSlot[2], h, mm(128), mm(26), mm(3), 0.003f, kBodyShade);
    b.top(L::kSlot[0], L::kSlot[2], h + 0.003f, mm(116), mm(19), mm(1), 0.0008f, kHole);
    b.top(-w / 2 + mm(40), kz1 - mm(12), h, mm(6), mm(4), mm(1), 0.003f, kLed);
    for (int i = 0; i < 10; ++i)
        b.top(-w / 2 + mm(70) + mm(9) * static_cast<float>(i), -d / 2 + mm(20), h, mm(4), mm(30), mm(1), 0.001f, kGroove);
}

}  // namespace

CartridgeShape cartridgeShape() {
    // A Konami cartridge's: 112 x 68 x 16 mm, its label over most of its front; all but 30 mm
    // of it goes in.
    return {mm(112), mm(68), mm(16), mm(96), mm(36), mm(6), mm(38), mm(116)};
}

void buildCartridgeModel(std::vector<float>& out) {
    Builder b(out);
    const CartridgeShape c = cartridgeShape();
    const float t = c.d / 2, hw = c.w / 2, hh = c.h / 2, r = mm(4);
    b.prismZ(-t, t, {{-hw, -hh}, {hw, -hh}, {hw, hh - r}, {hw - r, hh}, {-hw + r, hh}, {-hw, hh - r}}, kCart);
    b.slab(-hw + mm(6), -hh - mm(0.05f), hw - mm(6), -hh + mm(1.5f), -t + mm(2), t - mm(2), kHole);
    const float e = mm(1);
    b.slab(-c.labelW / 2 - e, c.labelY - c.labelH / 2 - e, c.labelW / 2 + e, c.labelY + c.labelH / 2 + e, t, t + mm(0.1f), kGroove);
}

void buildConsoleModel(ConsoleModel model, std::vector<float>& out) {
    Builder b(out);
    msx(b, model == ConsoleModel::Msx2);
}

}  // namespace plummsx
