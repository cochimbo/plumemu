#include "console_models.h"

#include "render/model_builder.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace plumnin {

namespace {

using plum::model::Builder;
using plum::model::Colour;
using plum::model::kPi;

// The plastics and the rest, as their real colours look under the scene's light.
constexpr Colour kBlack{0.045f, 0.045f, 0.052f};
constexpr Colour kBlackSoft{0.065f, 0.065f, 0.075f};
constexpr Colour kHole{0.008f, 0.008f, 0.01f};
constexpr Colour kGroove{0.02f, 0.02f, 0.024f};
constexpr Colour kFlap{0.1f, 0.1f, 0.11f};
constexpr Colour kButton{0.12f, 0.12f, 0.135f};
constexpr Colour kGbGrey{0.62f, 0.61f, 0.57f};
constexpr Colour kGbBezel{0.24f, 0.24f, 0.29f};
constexpr Colour kGbMagenta{0.5f, 0.08f, 0.28f};
constexpr Colour kGbcTeal{0.08f, 0.5f, 0.5f};
constexpr Colour kNesLight{0.6f, 0.6f, 0.58f};
constexpr Colour kNesDark{0.26f, 0.26f, 0.28f};
constexpr Colour kSnesGrey{0.66f, 0.66f, 0.64f};
constexpr Colour kSnesDeck{0.45f, 0.45f, 0.47f};
constexpr Colour kSnesPurple{0.32f, 0.28f, 0.5f};
constexpr Colour kGbaIndigo{0.17f, 0.15f, 0.42f};
constexpr Colour kGbaGrey{0.2f, 0.2f, 0.23f};

// The slot of a cartridge: the mouth and its two spring flaps, closed in the middle.
void slot(Builder& b, float x, float z, float y, float w, float d) {
    b.top(x, z, y, w + 0.04f, d + 0.04f, 0.03f, 0.004f, kBlackSoft);
    b.top(x, z, y + 0.004f, w, d, 0.02f, 0.002f, kHole);
    b.top(x, z - d * 0.26f, y + 0.006f, w * 0.97f, d * 0.44f, 0.006f, 0.002f, kFlap);
    b.top(x, z + d * 0.26f, y + 0.006f, w * 0.97f, d * 0.44f, 0.006f, 0.002f, kFlap);
}

constexpr Colour kBoard{0.06f, 0.24f, 0.12f};
constexpr Colour kContact{0.8f, 0.62f, 0.24f};

float mm(float v) { return v / 135.0f; }

// A handheld standing up: its body, the screen's frame (the screen itself is drawn apart,
// to light up), the pad, A and B, Select and Start, the speaker and the slot on top.
void handheld(Builder& b, float w, float h, float frontZ, float depth, const float* slotAt, const float* screen,
              const float* led, Colour body, Colour bezel) {
    b.frame(0, h / 2, 0, true);
    b.loft(0, 0, w, h, 0.06f, {{frontZ - depth, 0.01f}, {frontZ - depth + 0.012f, 0}, {frontZ - 0.012f, 0}, {frontZ, 0.01f}}, body, true, 8);
    b.frame(0, 0, 0, false);
    const float z = frontZ;
    b.front(screen[0], screen[1], z, screen[2] + 0.2f, screen[3] + 0.13f, 0.03f, 0.002f, bezel);
    const float padY = screen[1] - screen[3] / 2 - 0.3f;
    b.front(-w * 0.27f, padY, z, 0.2f, 0.065f, 0.012f, 0.02f, kBlackSoft);
    b.front(-w * 0.27f, padY, z, 0.065f, 0.2f, 0.012f, 0.02f, kBlackSoft);
    b.front(w * 0.33f, padY + 0.04f, z, 0.11f, 0.11f, 0.055f, 0.018f, kGbMagenta);
    b.front(w * 0.14f, padY - 0.02f, z, 0.11f, 0.11f, 0.055f, 0.018f, kGbMagenta);
    b.front(-0.07f, padY - 0.2f, z, 0.1f, 0.03f, 0.015f, 0.008f, kButton);
    b.front(0.07f, padY - 0.2f, z, 0.1f, 0.03f, 0.015f, 0.008f, kButton);
    for (int i = 0; i < 5; ++i) b.front(w * 0.28f + 0.04f * static_cast<float>(i), 0.1f, z, 0.015f, 0.14f, 0.006f, 0.002f, kHole);
    b.front(led[0], led[1], z, 0.035f, 0.035f, 0.017f, 0.002f, kBlackSoft);
    slot(b, slotAt[0], slotAt[2], slotAt[1] - 0.006f, 0.45f, 0.09f);
}

void gameBoy(Builder& b) {
    using L = ConsoleLayout;
    handheld(b, mm(90), L::kGbSlot[1], L::kGbFrontZ, mm(32), L::kGbSlot, L::kGbScreen, L::kGbLed, kGbGrey, kGbBezel);
}

void gameBoyColor(Builder& b) {
    using L = ConsoleLayout;
    handheld(b, mm(78), L::kGbcSlot[1], L::kGbcFrontZ, mm(27.4f), L::kGbcSlot, L::kGbcScreen, L::kGbcLed, kGbcTeal, kBlack);
}

void gameBoyAdvance(Builder& b) {
    using L = ConsoleLayout;
    // The body across, with round ends; the screen's frame in the middle, the cross left of
    // it with Start and Select below, A and B to the right, the shoulders and the slot on top.
    const float w = mm(144.5f), h = L::kGbaSlot[1], depth = mm(24.5f), z = L::kGbaFrontZ;
    b.frame(0, h / 2, 0, true);
    b.loft(0, 0, w, h, 0.17f, {{z - depth, 0.012f}, {z - depth + 0.014f, 0}, {z - 0.014f, 0}, {z, 0.012f}}, kGbaIndigo, true, 10);
    b.frame(0, 0, 0, false);
    const float* sc = L::kGbaScreen;
    b.front(sc[0], sc[1], z, sc[2] + 0.12f, sc[3] + 0.08f, 0.025f, 0.002f, kBlack);
    const float padX = -w * 0.37f, padY = h * 0.52f;
    b.front(padX, padY, z, 0.17f, 0.055f, 0.01f, 0.018f, kBlackSoft);
    b.front(padX, padY, z, 0.055f, 0.17f, 0.01f, 0.018f, kBlackSoft);
    b.front(padX - 0.02f, h * 0.2f, z, 0.05f, 0.05f, 0.025f, 0.008f, kButton);
    b.front(padX - 0.02f, h * 0.1f, z, 0.05f, 0.05f, 0.025f, 0.008f, kButton);
    b.front(w * 0.4f, padY + 0.04f, z, 0.085f, 0.085f, 0.042f, 0.016f, kGbaGrey);
    b.front(w * 0.31f, padY - 0.02f, z, 0.085f, 0.085f, 0.042f, 0.016f, kGbaGrey);
    for (int i = 0; i < 4; ++i) b.front(w * 0.36f + 0.025f * static_cast<float>(i), h * 0.15f, z, 0.008f, 0.07f, 0.004f, 0.002f, kHole);
    b.front(L::kGbaLed[0], L::kGbaLed[1], z, 0.025f, 0.025f, 0.012f, 0.002f, kBlackSoft);
    // The shoulder buttons over the top corners, at the back.
    for (const float side : {-1.0f, 1.0f})
        b.top(side * w * 0.36f, z - depth * 0.55f, h - 0.012f, 0.2f, depth * 0.7f, 0.03f, 0.016f, kGbaGrey);
    slot(b, L::kGbaSlot[0], L::kGbaSlot[2], L::kGbaSlot[1] - 0.006f, mm(60), mm(9));
}

void nes(Builder& b) {
    using L = ConsoleLayout;
    // The dark lower half, the light upper one; the door at the front, the two buttons
    // and the light at its left, and the ribs on the top.
    const float w = mm(254), d = mm(203), mid = L::kNesHeight * 0.48f, front = L::kNesDoor[2];
    b.loft(0, front - d / 2, w, d, 0.01f, {{0, 0}, {mid, 0}}, kNesDark, true, 3);
    b.loft(0, front - d / 2, w, d, 0.01f, {{mid, 0}, {L::kNesHeight - 0.01f, 0}, {L::kNesHeight, 0.008f}}, kNesLight, false, 3);
    b.front(L::kNesDoor[0], L::kNesDoor[1], front, mm(140), mm(32), 0.01f, 0.003f, kNesLight);
    b.front(L::kNesDoor[0], L::kNesDoor[1] - mm(16), front, mm(140), mm(2), 0.002f, 0.004f, kGroove);
    b.front(L::kNesLed[0] + 0.14f, L::kNesLed[1], front, 0.12f, 0.08f, 0.01f, 0.012f, kButton);
    b.front(L::kNesLed[0] + 0.3f, L::kNesLed[1], front, 0.12f, 0.08f, 0.01f, 0.012f, kButton);
    for (int i = 0; i < 9; ++i) b.top(0.35f, front - 0.25f - 0.06f * static_cast<float>(i), L::kNesHeight, 0.9f, 0.02f, 0.005f, 0.002f, kGroove);
}

void snes(Builder& b) {
    using L = ConsoleLayout;
    // The body with its sloped front, the darker deck, the slot, POWER, RESET and EJECT.
    const float w = mm(200), d = mm(242);
    b.loft(0, 0, w, d, 0.06f, {{0, 0.02f}, {0.02f, 0}, {L::kSnesHeight - 0.08f, 0}, {L::kSnesHeight - 0.02f, 0.03f}}, kSnesGrey, true, 6);
    b.top(0, -0.05f, L::kSnesHeight - 0.02f, w * 0.85f, d * 0.75f, 0.05f, 0.008f, kSnesDeck);
    slot(b, L::kSnesSlot[0], L::kSnesSlot[2], L::kSnesSlot[1] - 0.006f, mm(138), mm(26));
    b.top(-0.52f, 0.3f, L::kSnesHeight - 0.012f, 0.2f, 0.25f, 0.03f, 0.02f, kSnesGrey);
    b.top(0.52f, 0.3f, L::kSnesHeight - 0.012f, 0.2f, 0.25f, 0.03f, 0.02f, kSnesGrey);
    b.top(0, 0.3f, L::kSnesHeight - 0.012f, 0.3f, 0.14f, 0.05f, 0.01f, kSnesPurple);
}

// The board's edge at the bottom of a cartridge, inside the shell's opening, with its
// row of gold contacts on both faces (`pitch` mm apart).
void contacts(Builder& b, float halfW, float bottom, int count, float pitch, float board) {
    b.slab(mm(-halfW - 1.5f), bottom - mm(0.2f), mm(halfW + 1.5f), bottom + mm(2.5f), mm(-board / 2 - 2.2f), mm(board / 2 + 2.2f), kHole);
    b.slab(mm(-halfW), bottom + mm(0.4f), mm(halfW), bottom + mm(6), mm(-board / 2), mm(board / 2), kBoard);
    const float first = -pitch * static_cast<float>(count - 1) / 2;
    for (int i = 0; i < count; ++i) {
        const float x = first + pitch * static_cast<float>(i);
        for (float side : {1.0f, -1.0f})
            b.slab(mm(x - pitch * 0.32f), bottom + mm(0.4f), mm(x + pitch * 0.32f), bottom + mm(5.2f),
                   side > 0 ? mm(board / 2) : mm(-board / 2 - 0.05f), side > 0 ? mm(board / 2 + 0.05f) : mm(-board / 2), kContact);
    }
}

// Ribs across the shell to hold it by, on its front (`side` 1) or back (-1).
void ribs(Builder& b, float halfW, float y0, float y1, int count, float t, float side) {
    for (int i = 0; i < count; ++i) {
        const float y = y0 + (y1 - y0) * static_cast<float>(i) / static_cast<float>(std::max(1, count - 1));
        const float z = side * t / 2;
        b.slab(mm(-halfW), mm(y - 0.6f), mm(halfW), mm(y + 0.6f), std::min(z, z + side * mm(0.7f)), std::max(z, z + side * mm(0.7f)), kGroove);
    }
}

// The groove around the label's recess.
void recess(Builder& b, const CartridgeShape& c) {
    const float z = c.d / 2, e = mm(1.2f);
    const float x0 = -c.labelW / 2 - e, x1 = c.labelW / 2 + e, y0 = c.labelY - c.labelH / 2 - e, y1 = c.labelY + c.labelH / 2 + e;
    b.slab(x0, y0, x1, y1, z, z + mm(0.2f), kGroove);
}

}  // namespace

CartridgeShape cartridgeShape(ConsoleSystem s) {
    switch (s) {
        // Game Boy (and Color): 57 x 65 x 8 mm, the label in the lower part; it goes into
        // the slot all but its top edge.
        case ConsoleSystem::GameBoy:
        case ConsoleSystem::GameBoyColor: return {mm(57), mm(65), mm(8), mm(47), mm(38), mm(-8), mm(61), mm(60)};
        // NES: 120 x 133 x 20 mm, the label over the upper part of the front.
        case ConsoleSystem::Nes: return {mm(120), mm(133), mm(20), mm(100), mm(76), mm(20), mm(100), mm(125)};
        // Game Boy Advance: 57.5 x 35 x 7.5 mm, the label over most of the front; it goes in
        // up to the last 10 mm.
        case ConsoleSystem::GameBoyAdvance: return {mm(57.5f), mm(35), mm(7.5f), mm(48.5f), mm(25), mm(3), mm(25), mm(60)};
        // Super Nintendo (the European and Japanese mould): 134 x 88 x 20 mm, about half of it
        // in the slot.
        default: return {mm(134), mm(88), mm(20), mm(104), mm(52), mm(8), mm(48), mm(138)};
    }
}

void buildCartridgeModel(ConsoleSystem s, std::vector<float>& out) {
    Builder b(out);
    const CartridgeShape c = cartridgeShape(s);
    const float t = c.d / 2;
    switch (s) {
        case ConsoleSystem::GameBoy:
        case ConsoleSystem::GameBoyColor:
            // Its top right corner cut off; the ridges to hold it by above the label.
            b.prismZ(-t, t, {{mm(-28.5f), mm(-32.5f)}, {mm(28.5f), mm(-32.5f)}, {mm(28.5f), mm(28.5f)}, {mm(24.5f), mm(32.5f)},
                             {mm(-27.5f), mm(32.5f)}, {mm(-28.5f), mm(31.5f)}}, s == ConsoleSystem::GameBoyColor ? kBlack : kGbGrey);
            ribs(b, 20, 20, 28, 3, c.d, 1);
            contacts(b, 24, mm(-32.5f), 32, 1.5f, 1.2f);
            break;
        case ConsoleSystem::GameBoyAdvance:
            // The top corners rounded off a little; the grip ridges along the top of the back.
            b.prismZ(-t, t, {{mm(-28.75f), mm(-17.5f)}, {mm(28.75f), mm(-17.5f)}, {mm(28.75f), mm(15)}, {mm(26.25f), mm(17.5f)},
                             {mm(-26.25f), mm(17.5f)}, {mm(-28.75f), mm(15)}}, kGbaGrey);
            ribs(b, 22, 12, 15.5f, 3, c.d, -1);
            contacts(b, 24, mm(-17.5f), 32, 1.5f, 1.0f);
            break;
        case ConsoleSystem::Nes:
            b.prismZ(-t, t, {{mm(-60), mm(-66.5f)}, {mm(60), mm(-66.5f)}, {mm(60), mm(66.5f)}, {mm(-60), mm(66.5f)}}, kNesDark);
            ribs(b, 50, -60, -30, 10, c.d, 1);
            contacts(b, 45, mm(-66.5f), 36, 2.54f, 1.6f);
            break;
        default:
            b.prismZ(-t, t, {{mm(-62), mm(-44)}, {mm(62), mm(-44)}, {mm(62), mm(30)}, {mm(67), mm(36)}, {mm(62), mm(44)},
                             {mm(-62), mm(44)}, {mm(-67), mm(36)}, {mm(-62), mm(30)}}, kSnesGrey);
            ribs(b, 55, -38, -20, 5, c.d, -1);
            contacts(b, 38, mm(-44), 31, 2.5f, 1.6f);
            break;
    }
    recess(b, c);
}

ConsoleModel consoleModelOf(ConsoleSystem s) {
    switch (s) {
        case ConsoleSystem::GameBoyColor: return ConsoleModel::GameBoyColor;
        case ConsoleSystem::Nes: return ConsoleModel::Nes;
        case ConsoleSystem::Snes: return ConsoleModel::Snes;
        case ConsoleSystem::GameBoyAdvance: return ConsoleModel::GameBoyAdvance;
        default: return ConsoleModel::GameBoy;
    }
}

void buildConsoleModel(ConsoleModel model, std::vector<float>& out) {
    Builder b(out);
    switch (model) {
        case ConsoleModel::GameBoy: gameBoy(b); break;
        case ConsoleModel::GameBoyColor: gameBoyColor(b); break;
        case ConsoleModel::Nes: nes(b); break;
        case ConsoleModel::Snes: snes(b); break;
        case ConsoleModel::GameBoyAdvance: gameBoyAdvance(b); break;
        default: break;
    }
}

}  // namespace plumnin
