#include "console_models.h"

#include "render/model_builder.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace plumws {

namespace {

using plum::model::Builder;
using plum::model::Colour;
using plum::model::kPi;

// The plastics and the rest, as their real colours look under the scene's light.
constexpr Colour kWhite{0.82f, 0.82f, 0.8f};
constexpr Colour kWhiteShade{0.7f, 0.7f, 0.69f};
constexpr Colour kBlue{0.36f, 0.5f, 0.72f};
constexpr Colour kBlueShade{0.28f, 0.4f, 0.6f};
constexpr Colour kBezel{0.1f, 0.1f, 0.12f};
constexpr Colour kGrey{0.35f, 0.35f, 0.37f};
constexpr Colour kBlackSoft{0.065f, 0.065f, 0.075f};
constexpr Colour kHole{0.008f, 0.008f, 0.01f};
constexpr Colour kGroove{0.02f, 0.02f, 0.024f};
constexpr Colour kCartGrey{0.42f, 0.42f, 0.44f};
constexpr Colour kCartBlack{0.07f, 0.07f, 0.08f};

float mm(float v) { return v / 135.0f; }

// A WonderSwan held horizontally: a rounded slab, the screen in a dark bezel a little to the
// right of the middle, the Y cross over the X cross on the left (four buttons each), A and
// B on the right, Start under them, and the cartridge in a recess at the back.
void wonderSwan(Builder& b, bool color) {
    using L = ConsoleLayout;
    const float w = color ? L::kWscWidth : L::kWsWidth, h = L::kHeight, d = L::kDepth;
    const Colour body = color ? kBlue : kWhite, shade = color ? kBlueShade : kWhiteShade;
    const float* sc = color ? L::kWscScreen : L::kWsScreen;
    // The body, standing on its bottom edge: a loft upwards with its corners rounded as seen
    // from the front, made in the front's frame (its y the world's z).
    b.frame(0, h / 2, 0, true);
    b.loft(0, 0, w, h, mm(14), {{-d / 2, 0.006f}, {-d / 2 + 0.006f, 0}, {d / 2 - 0.008f, 0}, {d / 2, 0.008f}}, body, true, 8);
    b.frame(0, 0, 0, false);
    const float f = d / 2;
    // The screen's bezel, the screen and the grip's groove round it.
    b.front(sc[0], sc[1], f, sc[2] + mm(12), sc[3] + mm(10), mm(4), 0.002f, kBezel);
    b.front(sc[0], sc[1], f, sc[2], sc[3], mm(1), 0.0025f, kGroove);
    // The Y cross over the X cross, at the left; the four buttons of each.
    const float cx = -w / 2 + mm(18);
    for (const float cy : {mm(52), mm(24)}) {
        const float r = cy > mm(40) ? mm(6) : mm(7.5f);
        const float s = cy > mm(40) ? mm(4) : mm(5.5f);
        b.front(cx, cy, f, r * 2 + s * 1.6f, r * 2 + s * 1.6f, r + s * 0.8f, 0.0015f, shade);
        for (const auto [dx, dy] : {std::pair{0.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, -1.0f}, {-1.0f, 0.0f}})
            b.front(cx + dx * r, cy + dy * r, f, s, s, s / 2, 0.004f, kGrey);
    }
    // A and B, slanted, at the right, and Start under them.
    const float ax = w / 2 - mm(14);
    b.front(ax, mm(40), f, mm(9), mm(9), mm(4.5f), 0.004f, kGrey);
    b.front(ax - mm(11), mm(33), f, mm(9), mm(9), mm(4.5f), 0.004f, kGrey);
    b.front(ax - mm(4), mm(14), f, mm(8), mm(3.5f), mm(1.7f), 0.003f, kGrey);
    // The sound's grille: a row of slits under the screen's right.
    for (int i = 0; i < 5; ++i) b.front(sc[0] + sc[2] / 2 - mm(3) - mm(3) * static_cast<float>(i), mm(14), f, mm(1.2f), mm(6), mm(0.6f), 0.001f, kGroove);
    // The power switch on the top, at the left.
    b.top(-w / 2 + mm(16), 0, h, mm(10), mm(5), mm(1.5f), 0.003f, kGrey);
    // The cartridge's recess, at the back, open at the top: dark inside, wider than the card.
    b.slab(L::kSlot[0] - mm(25), mm(3), L::kSlot[0] + mm(25), h - 0.0005f, -d / 2 - 0.0008f, -d / 2 + 0.0005f, shade);
    b.top(L::kSlot[0], L::kSlot[2], h, mm(50), mm(9), mm(1), 0.0008f, kHole);
}

}  // namespace

CartridgeShape cartridgeShape() {
    // 49 x 62 x 8 mm, its label over most of its back (its +z here); all but 4 mm of it goes
    // into the console.
    return {mm(49), mm(62), mm(8), mm(42), mm(44), mm(2), mm(58), mm(50)};
}

void buildCartridgeModel(bool color, std::vector<float>& out) {
    Builder b(out);
    const CartridgeShape c = cartridgeShape();
    const float t = c.d / 2, hw = c.w / 2, hh = c.h / 2, r = mm(4);
    const Colour shell = color ? kCartBlack : kCartGrey;
    // The body, its top corners rounded off, a ridge along the top to pull it out by.
    b.prismZ(-t, t, {{-hw, -hh}, {hw, -hh}, {hw, hh - r}, {hw - r * 0.3f, hh - r * 0.3f}, {hw - r, hh}, {-hw + r, hh},
                     {-hw + r * 0.3f, hh - r * 0.3f}, {-hw, hh - r}}, shell);
    b.slab(-hw + mm(4), hh - mm(4), hw - mm(4), hh - mm(2.5f), t, t + mm(0.4f), kGroove);
    // The contacts' opening along the bottom.
    b.slab(-hw + mm(5), -hh - mm(0.05f), hw - mm(5), -hh + mm(1.5f), -t + mm(1.5f), t - mm(1.5f), kHole);
    // The groove around the label.
    const float e = mm(1);
    b.slab(-c.labelW / 2 - e, c.labelY - c.labelH / 2 - e, c.labelW / 2 + e, c.labelY + c.labelH / 2 + e, t, t + mm(0.1f), kGroove);
}

void buildConsoleModel(ConsoleModel model, std::vector<float>& out) {
    Builder b(out);
    wonderSwan(b, model == ConsoleModel::WonderSwanColor);
}

}  // namespace plumws
