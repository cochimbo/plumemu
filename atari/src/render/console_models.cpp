#include "console_models.h"

#include "render/model_builder.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace plumatari {

namespace {

using plum::model::Builder;
using plum::model::Colour;
using plum::model::kPi;

// The plastics, the wood and the rest, as their real colours look under the scene's light.
constexpr Colour kBlack{0.06f, 0.06f, 0.065f};
constexpr Colour kRib{0.035f, 0.035f, 0.04f};
constexpr Colour kWood{0.36f, 0.2f, 0.09f};
constexpr Colour kWoodDark{0.25f, 0.13f, 0.05f};
constexpr Colour kSilver{0.62f, 0.62f, 0.6f};
constexpr Colour kHole{0.008f, 0.008f, 0.01f};
constexpr Colour kGroove{0.02f, 0.02f, 0.024f};
constexpr Colour kCart{0.075f, 0.075f, 0.08f};
constexpr Colour kChrome{0.55f, 0.56f, 0.58f};

float mm(float v) { return v / 135.0f; }

// An Atari 2600: a black wedge whose front slopes up to a ribbed deck across the back; the
// deck's front is the woodgrain panel, the four switches stand on its top, two at each side,
// and the cartridge slot is in the middle between them.
void atari2600(Builder& b) {
    using L = ConsoleLayout;
    const float w = L::kWidth, hd = L::kDepth / 2, h = L::kHeight;
    const float deckY = mm(58), deckZ = mm(22);  // where the slope meets the deck
    // The lower body, its front sloping up to the deck.
    b.prismX(-w / 2, w / 2, {{-hd, 0}, {hd, 0}, {hd, mm(26)}, {hd - mm(6), mm(31)}, {deckZ, deckY}, {-hd, deckY}}, kBlack);
    // Ribs across the slope.
    for (int i = 1; i < 9; ++i) {
        const float t = static_cast<float>(i) / 9.0f;
        const float z = hd - mm(6) + (deckZ - hd + mm(6)) * t, y = mm(31) + (deckY - mm(31)) * t;
        b.prismX(-w / 2 + mm(12), w / 2 - mm(12), {{z - mm(2), y + mm(0.4f)}, {z + mm(2), y - mm(0.8f)}, {z + mm(2), y + mm(0.4f)}, {z - mm(2), y + mm(1.4f)}}, kRib);
    }
    // The deck, and the woodgrain panel on its front with a few darker grains.
    b.box(0, deckY - mm(1), h, (deckZ - hd) / 2, w, deckZ + hd, kBlack);
    b.slab(-w / 2 + mm(2), deckY, w / 2 - mm(2), h - mm(3), deckZ, deckZ + mm(1.5f), kWood);
    for (int i = 0; i < 4; ++i) {
        const float y = deckY + mm(4) + mm(5) * static_cast<float>(i), x = mm(30) * static_cast<float>(i % 2 ? 1 : -1);
        b.slab(-w / 2 + mm(8) + x, y, w / 2 - mm(40) + x, y + mm(0.8f), deckZ + mm(1.5f), deckZ + mm(1.7f), kWoodDark);
    }
    // Ribs along the deck's top, at each side of the slot.
    for (int i = 0; i < 12; ++i) {
        const float z = -hd + mm(12) + mm(9) * static_cast<float>(i);
        for (const float sx : {-1.0f, 1.0f}) b.top(sx * (w / 4 + mm(30)), z, h, w / 2 - mm(90), mm(3), mm(1), 0.002f, kRib);
    }
    // The four switches: a lever in a dark slot, two at each side, near the front.
    for (const float x : {mm(-145), mm(-110), mm(110), mm(145)}) {
        b.top(x, deckZ - mm(14), h, mm(10), mm(22), mm(2), 0.0015f, kHole);
        b.box(x, h, h + mm(11), deckZ - mm(14), mm(7), mm(7), kSilver);
    }
    // The cartridge slot: a raised surround, the opening and its dust flap.
    b.top(L::kSlot[0], L::kSlot[2], h, mm(100), mm(36), mm(3), mm(2), kBlack);
    b.top(L::kSlot[0], L::kSlot[2], h + mm(2), mm(86), mm(25), mm(1), 0.0008f, kHole);
}

// An Atari 7800: a black wedge, its front sloping up to a flat top, a brushed silver band
// across the slope, the cartridge slot in the middle of the top, the four buttons (Power,
// Pause, Select, Reset) at its right and the joystick ports in the front.
void atari7800(Builder& b) {
    using L = ConsoleLayout7800;
    const float w = L::kWidth, hd = L::kDepth / 2, h = L::kHeight;
    const float slopeZ = hd - mm(70), lowY = mm(30);
    b.prismX(-w / 2, w / 2, {{-hd, 0}, {hd, 0}, {hd, lowY}, {slopeZ, h}, {-hd, h}}, kBlack);
    // The silver band, a little proud of the slope's middle.
    auto onSlope = [&](float t, float out) {
        const float z = hd + (slopeZ - hd) * t, y = lowY + (h - lowY) * t;
        const float nz = (h - lowY), ny = (hd - slopeZ), l = std::sqrt(nz * nz + ny * ny);
        return std::pair<float, float>{z + nz / l * out, y + ny / l * out};
    };
    b.prismX(-w / 2 + mm(6), w / 2 - mm(6), {onSlope(0.3f, 0), onSlope(0.7f, 0), onSlope(0.7f, mm(0.8f)), onSlope(0.3f, mm(0.8f))}, kChrome);
    // Ribs on the slope under the band.
    for (int i = 1; i < 4; ++i) {
        const float t = 0.07f * static_cast<float>(i);
        b.prismX(-w / 2 + mm(10), w / 2 - mm(10), {onSlope(t, 0), onSlope(t + 0.025f, 0), onSlope(t + 0.025f, mm(0.6f)), onSlope(t, mm(0.6f))}, kRib);
    }
    // The slot: a raised surround, the opening.
    b.top(L::kSlot[0], L::kSlot[2], h, mm(104), mm(40), mm(4), mm(2), kBlack);
    b.top(L::kSlot[0], L::kSlot[2], h + mm(2), mm(88), mm(26), mm(1), 0.0008f, kHole);
    // The four buttons at the right of the top, near its front.
    for (int i = 0; i < 4; ++i) {
        const float x = mm(68) + mm(17) * static_cast<float>(i);
        b.top(x, slopeZ - mm(16), h, mm(12), mm(9), mm(2), mm(2.5f), i == 0 ? kGroove : kChrome);
    }
    // The joystick ports in the front, at the left.
    for (const float x : {mm(-110), mm(-80)}) b.front(x, lowY / 2, hd, mm(20), mm(11), mm(3), 0.0012f, kHole);
}

// An Atari 5200 (four ports): a big black wedge, its front sloping up under a brushed
// silver band to a flat top; the cartridge slot with its flap in the middle of the top, the
// controllers' compartment behind it under a ribbed lid, and the four ports in the front.
void atari5200(Builder& b) {
    using L = ConsoleLayout5200;
    const float w = L::kWidth, hd = L::kDepth / 2, h = L::kHeight;
    const float slopeZ = hd - mm(95), lowY = mm(40);
    b.prismX(-w / 2, w / 2, {{-hd, 0}, {hd, 0}, {hd, lowY}, {slopeZ, h}, {-hd, h}}, kBlack);
    auto onSlope = [&](float t, float out) {
        const float z = hd + (slopeZ - hd) * t, y = lowY + (h - lowY) * t;
        const float nz = (h - lowY), ny = (hd - slopeZ), l = std::sqrt(nz * nz + ny * ny);
        return std::pair<float, float>{z + nz / l * out, y + ny / l * out};
    };
    // The silver band across the slope, and ribs under it.
    b.prismX(-w / 2 + mm(8), w / 2 - mm(8), {onSlope(0.45f, 0), onSlope(0.85f, 0), onSlope(0.85f, mm(0.8f)), onSlope(0.45f, mm(0.8f))}, kChrome);
    for (int i = 1; i < 5; ++i) {
        const float t = 0.08f * static_cast<float>(i);
        b.prismX(-w / 2 + mm(12), w / 2 - mm(12), {onSlope(t, 0), onSlope(t + 0.03f, 0), onSlope(t + 0.03f, mm(0.6f)), onSlope(t, mm(0.6f))}, kRib);
    }
    // The slot's surround, its opening and the flap's line.
    b.top(L::kSlot[0], L::kSlot[2], h, mm(140), mm(44), mm(4), mm(3), kBlack);
    b.top(L::kSlot[0], L::kSlot[2], h + mm(3), mm(124), mm(28), mm(1), 0.0008f, kHole);
    // The controllers' compartment: its lid at the back with ribs across it.
    b.top(0, -hd + mm(55), h, w - mm(40), mm(80), mm(1), 0.002f, kGroove);
    for (int i = 0; i < 8; ++i) b.top(0, -hd + mm(22) + mm(9) * static_cast<float>(i), h + mm(1), w - mm(60), mm(3), mm(1), 0.001f, kRib);
    // The power button and its light at the left of the top, near the band.
    b.top(-w / 2 + mm(40), slopeZ - mm(18), h, mm(16), mm(10), mm(2), mm(2.5f), kChrome);
    b.top(-w / 2 + mm(62), slopeZ - mm(18), h, mm(4), mm(4), mm(1), mm(0.5f), kHole);
    // The four controller ports in the front.
    for (int i = 0; i < 4; ++i) {
        const float x = mm(-120) + mm(80) * static_cast<float>(i);
        b.front(x, lowY / 2, hd, mm(28), mm(14), mm(3), 0.0012f, kHole);
    }
}

// A rounded rectangle's outline (x, y), its corners of radius r: a prismZ's section.
std::vector<std::pair<float, float>> roundedOutline(float x0, float y0, float x1, float y1, float r) {
    std::vector<std::pair<float, float>> p;
    const float cx[4] = {x1 - r, x0 + r, x0 + r, x1 - r}, cy[4] = {y1 - r, y1 - r, y0 + r, y0 + r};
    for (int q = 0; q < 4; ++q)
        for (int i = 0; i < 6; ++i) {
            const float a = (static_cast<float>(q) + static_cast<float>(i) / 5.0f) * kPi / 2;
            p.emplace_back(cx[q] + r * std::cos(a), cy[q] + r * std::sin(a));
        }
    return p;
}

// An Atari Lynx II, standing on its long bottom edge: a black body with rounded ends, the
// screen in the middle of its front, the cross at the left, A and B at the right with
// Option 1, Option 2 and Pause under them, the speaker's slots at the bottom left, and the
// cartridge slot in the top of the right grip, at the back.
void lynx(Builder& b) {
    using L = ConsoleLayoutLynx;
    const float hw = L::kWidth / 2, h = L::kHeight, hd = L::kDepth / 2;
    b.prismZ(-hd, hd, roundedOutline(-hw, 0, hw, h, mm(24)), kBlack);
    // The grips swell out at the back.
    for (const float x : {-hw + mm(42), hw - mm(42)})
        b.prismZ(-hd - mm(5), -hd, roundedOutline(x - mm(36), mm(10), x + mm(36), h - mm(10), mm(16)), kBlack);
    // The screen's window, a little sunk, and its glass (the shelf draws the picture on it).
    b.front(L::kScreen[0], L::kScreen[1], hd, L::kScreen[2] + mm(22), L::kScreen[3] + mm(18), mm(4), mm(0.6f), kRib);
    b.front(L::kScreen[0], L::kScreen[1], hd + mm(0.6f), L::kScreen[2], L::kScreen[3], mm(1), mm(0.3f), kHole);
    // The cross.
    const float px = -hw + mm(36), py = h / 2 + mm(6);
    b.front(px, py, hd, mm(30), mm(30), mm(15), mm(0.5f), kRib);
    b.front(px, py, hd + mm(0.5f), mm(24), mm(8), mm(1.5f), mm(2.5f), kGroove);
    b.front(px, py, hd + mm(0.5f), mm(8), mm(24), mm(1.5f), mm(2.5f), kGroove);
    // A and B, each a round button, B lower and inner.
    b.front(hw - mm(26), py + mm(8), hd, mm(12), mm(12), mm(6), mm(2.5f), kGroove);
    b.front(hw - mm(44), py - mm(4), hd, mm(12), mm(12), mm(6), mm(2.5f), kGroove);
    // Option 1, Option 2 and Pause.
    for (int i = 0; i < 3; ++i) b.front(hw - mm(54) + mm(14) * static_cast<float>(i), mm(18), hd, mm(9), mm(4), mm(2), mm(1.2f), kRib);
    // The speaker's slots, the power button and its light.
    for (int i = 0; i < 4; ++i) b.front(-hw + mm(24) + mm(6) * static_cast<float>(i), mm(18), hd, mm(2.5f), mm(10), mm(1.2f), mm(0.3f), kHole);
    b.front(-hw + mm(62), mm(16), hd, mm(8), mm(4), mm(2), mm(1.2f), kRib);
    b.front(L::kLed[0], L::kLed[1], hd, mm(3), mm(3), mm(1.5f), mm(0.4f), kHole);
    // The slot: a raised lip on the top and the opening in it.
    b.top(L::kSlot[0], L::kSlot[2], h, mm(60), mm(9), mm(2), mm(1), kBlack);
    b.top(L::kSlot[0], L::kSlot[2], h + mm(1), mm(55), mm(5), mm(1), 0.0008f, kHole);
}

}  // namespace

CartridgeShape lynxCartridgeShape() {
    // 52 x 36 x 4 mm, its label over most of its front; it goes in to under its top lip.
    return {mm(52), mm(36), mm(4), mm(44), mm(22), mm(3), mm(28), mm(55)};
}

void buildLynxCartridgeModel(std::vector<float>& out) {
    Builder b(out);
    const CartridgeShape c = lynxCartridgeShape();
    const float t = c.d / 2, hw = c.w / 2, hh = c.h / 2;
    b.prismZ(-t, t, roundedOutline(-hw, -hh, hw, hh, mm(2)), kCart);
    // The lip along its top that stays out of the slot, and the contacts' edge.
    b.slab(-hw, hh - mm(5), hw, hh, -t - mm(0.8f), t + mm(0.3f), kCart);
    b.slab(-hw + mm(4), -hh - mm(0.05f), hw - mm(4), -hh + mm(1), -t + mm(0.6f), t - mm(0.6f), kHole);
    const float e = mm(0.8f);
    b.slab(-c.labelW / 2 - e, c.labelY - c.labelH / 2 - e, c.labelW / 2 + e, c.labelY + c.labelH / 2 + e, t, t + mm(0.1f), kGroove);
}

CartridgeShape cartridgeShape(bool is7800) {
    // 81 x 104 x 22 mm (a 7800's 116 mm tall), its label over the upper part of its front; it
    // goes into the console up to under the label.
    if (is7800) return {mm(81), mm(116), mm(22), mm(70), mm(52), mm(26), mm(58), mm(86)};
    return {mm(81), mm(104), mm(22), mm(70), mm(46), mm(24), mm(54), mm(86)};
}

void buildCartridgeModel(std::vector<float>& out, bool is7800) {
    Builder b(out);
    const CartridgeShape c = cartridgeShape(is7800);
    const float t = c.d / 2, hw = c.w / 2, hh = c.h / 2, r = mm(5);
    // The body, its top corners rounded off and its bottom a little narrower.
    b.prismZ(-t, t, {{-hw + mm(2), -hh}, {hw - mm(2), -hh}, {hw, -hh + mm(40)}, {hw, hh - r}, {hw - r * 0.3f, hh - r * 0.3f},
                     {hw - r, hh}, {-hw + r, hh}, {-hw + r * 0.3f, hh - r * 0.3f}, {-hw, hh - r}, {-hw, -hh + mm(40)}}, kCart);
    // The grip's ribs on each side, under the label.
    for (int i = 0; i < 5; ++i) {
        const float y = -hh + mm(46) + mm(4) * static_cast<float>(i);
        b.slab(-hw - mm(0.4f), y, -hw + mm(1), y + mm(1.5f), -t + mm(3), t - mm(3), kGroove);
        b.slab(hw - mm(1), y, hw + mm(0.4f), y + mm(1.5f), -t + mm(3), t - mm(3), kGroove);
    }
    // The dust cover's line across the front, low down, and the contacts' opening.
    b.slab(-hw + mm(4), -hh + mm(30), hw - mm(4), -hh + mm(31), t, t + mm(0.3f), kGroove);
    b.slab(-hw + mm(8), -hh - mm(0.05f), hw - mm(8), -hh + mm(1.5f), -t + mm(3), t - mm(3), kHole);
    // The groove around the label.
    const float e = mm(1);
    b.slab(-c.labelW / 2 - e, c.labelY - c.labelH / 2 - e, c.labelW / 2 + e, c.labelY + c.labelH / 2 + e, t, t + mm(0.1f), kGroove);
}

CartridgeShape cartridgeShape5200() {
    // 114 x 108 x 22 mm, its label over the upper part of its front; it goes in to under it.
    return {mm(114), mm(108), mm(22), mm(100), mm(50), mm(24), mm(56), mm(124)};
}

void buildCartridgeModel5200(std::vector<float>& out) {
    Builder b(out);
    const CartridgeShape c = cartridgeShape5200();
    const float t = c.d / 2, hw = c.w / 2, hh = c.h / 2, r = mm(6);
    b.prismZ(-t, t, {{-hw + mm(3), -hh}, {hw - mm(3), -hh}, {hw, -hh + mm(30)}, {hw, hh - r}, {hw - r * 0.3f, hh - r * 0.3f},
                     {hw - r, hh}, {-hw + r, hh}, {-hw + r * 0.3f, hh - r * 0.3f}, {-hw, hh - r}, {-hw, -hh + mm(30)}}, kCart);
    // Ribs across the top, the contacts' opening and the groove around the label.
    for (int i = 0; i < 4; ++i) {
        const float y = hh - mm(4) - mm(3) * static_cast<float>(i);
        b.slab(-hw + mm(6), y - mm(0.8f), hw - mm(6), y, t, t + mm(0.3f), kGroove);
    }
    b.slab(-hw + mm(10), -hh - mm(0.05f), hw - mm(10), -hh + mm(1.5f), -t + mm(3), t - mm(3), kHole);
    const float e = mm(1);
    b.slab(-c.labelW / 2 - e, c.labelY - c.labelH / 2 - e, c.labelW / 2 + e, c.labelY + c.labelH / 2 + e, t, t + mm(0.1f), kGroove);
}

void buildConsoleModel(ConsoleModel model, std::vector<float>& out) {
    Builder b(out);
    if (model == ConsoleModel::Atari7800) atari7800(b);
    else if (model == ConsoleModel::Atari5200) atari5200(b);
    else if (model == ConsoleModel::Lynx) lynx(b);
    else atari2600(b);
}

}  // namespace plumatari
