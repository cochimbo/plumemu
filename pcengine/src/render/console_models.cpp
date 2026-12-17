#include "console_models.h"

#include "render/model_builder.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace plumpce {

namespace {

using plum::model::Builder;
using plum::model::Colour;
using plum::model::kPi;

// The plastics and the rest, as their real colours look under the scene's light.
constexpr Colour kWhite{0.8f, 0.8f, 0.78f};
constexpr Colour kWhiteShade{0.7f, 0.7f, 0.68f};
constexpr Colour kDeck{0.18f, 0.18f, 0.2f};
constexpr Colour kBlackSoft{0.065f, 0.065f, 0.075f};
constexpr Colour kHole{0.008f, 0.008f, 0.01f};
constexpr Colour kGroove{0.02f, 0.02f, 0.024f};
constexpr Colour kOrange{0.75f, 0.32f, 0.08f};
constexpr Colour kCard{0.72f, 0.72f, 0.7f};
constexpr Colour kContact{0.8f, 0.62f, 0.24f};

float mm(float v) { return v / 135.0f; }

// The first PC Engine: a white square box, a dark panel over the back of its top with the
// ridges of its vents, the HuCard slot in the middle of its front with the power switch
// over it (it locks the card in), and the pad's round port at the right.
void pcEngine(Builder& b) {
    using L = ConsoleLayout;
    const float w = L::kWidth, d = L::kDepth, h = L::kHeight, front = d / 2;
    b.loft(0, 0, w, d, 0.02f, {{0, 0.012f}, {0.012f, 0}, {h - 0.014f, 0}, {h, 0.01f}}, kWhite, true, 6);
    // The panel and its vents.
    b.top(0, -d * 0.22f, h, w * 0.9f, d * 0.5f, 0.02f, 0.006f, kDeck);
    for (int i = 0; i < 8; ++i) b.top(0, -d * 0.4f + 0.045f * static_cast<float>(i), h + 0.006f, w * 0.75f, 0.012f, 0.004f, 0.002f, kGroove);
    // A groove across the front of the top.
    b.top(0, front - mm(30), h, w * 0.94f, mm(1.5f), 0.002f, 0.002f, kWhiteShade);
    // The slot: its frame, the mouth and the dark inside.
    b.front(L::kSlot[0], L::kSlot[1], front, mm(64), mm(9), 0.01f, 0.004f, kWhiteShade);
    b.front(L::kSlot[0], L::kSlot[1], front, mm(58), mm(4), 0.004f, 0.006f, kHole);
    // The power switch on the top's front edge, over the slot, and its orange mark.
    b.top(mm(30), front - mm(12), h, mm(18), mm(10), 0.006f, 0.008f, kBlackSoft);
    b.top(mm(30), front - mm(12), h + 0.008f, mm(5), mm(6), 0.003f, 0.002f, kOrange);
    // The pad's port.
    b.front(mm(50), L::kSlot[1], front, mm(13), mm(13), mm(6.5f), 0.003f, kBlackSoft);
    b.front(mm(50), L::kSlot[1], front, mm(9), mm(9), mm(4.5f), 0.005f, kHole);
}

}  // namespace

CartridgeShape hucardShape() {
    // 54 x 85 x 2.5 mm, the size of a credit card, a little thicker; the label covers most of
    // its front, above the contacts; all but 14 mm of it goes into the slot.
    return {mm(54), mm(85), mm(2.5f), mm(48), mm(64), mm(6), mm(71), mm(58)};
}

void buildHuCardModel(std::vector<float>& out) {
    Builder b(out);
    const CartridgeShape c = hucardShape();
    const float t = c.d / 2, hw = c.w / 2, hh = c.h / 2, r = mm(3);
    // Its body with the top corners rounded off.
    b.prismZ(-t, t, {{-hw, -hh}, {hw, -hh}, {hw, hh - r}, {hw - r * 0.3f, hh - r * 0.3f}, {hw - r, hh}, {-hw + r, hh},
                     {-hw + r * 0.3f, hh - r * 0.3f}, {-hw, hh - r}}, kCard);
    // The 38 contacts along its bottom end, on the back.
    constexpr int kContacts = 38;
    const float pitch = mm(1.25f), first = -pitch * (kContacts - 1) / 2;
    for (int i = 0; i < kContacts; ++i) {
        const float x = first + pitch * static_cast<float>(i);
        b.slab(x - pitch * 0.32f, -hh + mm(0.6f), x + pitch * 0.32f, -hh + mm(6), -t - mm(0.05f), -t, kContact);
    }
    // The groove around the label.
    const float e = mm(1);
    b.slab(-c.labelW / 2 - e, c.labelY - c.labelH / 2 - e, c.labelW / 2 + e, c.labelY + c.labelH / 2 + e, t, t + mm(0.1f), kGroove);
}

void buildConsoleModel(ConsoleModel model, std::vector<float>& out) {
    Builder b(out);
    if (model == ConsoleModel::PcEngine) pcEngine(b);
}

}  // namespace plumpce
