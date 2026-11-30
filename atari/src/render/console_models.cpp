#include "console_models.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace plumatari {

namespace {

constexpr float kPi = 3.14159265f;

struct Colour {
    float r, g, b;
};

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

// Writes triangles in a frame that is either the world's (y up) or one turned to face
// the viewer, where the builder's y is the world's z (towards the viewer) and the
// builder's z is the world's -y; so the same shapes make the parts of a front.
class Builder {
public:
    explicit Builder(std::vector<float>& out) : out_(out) {}

    // Everything after this is moved by (x, y, z) and, if `front`, turned to face +z.
    void frame(float x, float y, float z, bool front) {
        ox_ = x, oy_ = y, oz_ = z;
        front_ = front;
    }

    // A rounded rectangle (w x d, corners of radius r) lofted through rings at heights
    // y, each pulled in by its inset: bevels, tapers and domes. Caps on the top ring and,
    // if asked, the bottom one.
    void loft(float cx, float cz, float w, float d, float r, std::initializer_list<std::pair<float, float>> rings,
              Colour c, bool bottom = false, int corner = 8) {
        const std::vector<std::pair<float, float>> ring(rings);
        corner = std::max(corner, 2);
        const int n = corner * 4;
        auto point = [&](size_t k, int i, float* px, float* pz, float* nx, float* nz) {
            const float inset = ring[k].second;
            const float hx = std::max(w / 2 - inset, 0.0005f), hz = std::max(d / 2 - inset, 0.0005f);
            const float rr = std::clamp(r - inset, 0.0005f, std::min(hx, hz));
            const int q = i / corner;
            const float a = (static_cast<float>(q) + static_cast<float>(i % corner) / static_cast<float>(corner - 1)) * kPi / 2;
            const float ccx = (q == 0 || q == 3) ? hx - rr : -(hx - rr), ccz = (q == 0 || q == 1) ? hz - rr : -(hz - rr);
            const float ca = std::cos(a), sa = std::sin(a);
            *nx = ca, *nz = sa;
            *px = cx + ccx + rr * ca, *pz = cz + ccz + rr * sa;  // not through nx and nz: they may be the same
        };
        for (size_t k = 0; k + 1 < ring.size(); ++k) {
            const float y0 = ring[k].first, y1 = ring[k + 1].first, di = ring[k + 1].second - ring[k].second;
            for (int i = 0; i < n; ++i) {
                const int j = (i + 1) % n;
                float ax, az, anx, anz, bx, bz, bnx, bnz, cx0, cz0, cx1, cz1, dummy;
                point(k, i, &ax, &az, &anx, &anz);
                point(k, j, &bx, &bz, &bnx, &bnz);
                point(k + 1, i, &cx0, &cz0, &dummy, &dummy);
                point(k + 1, j, &cx1, &cz1, &dummy, &dummy);
                // Outwards and up as much as the ring steps in.
                const float dy = y1 - y0;
                const float na[3] = {anx * dy, di, anz * dy}, nb[3] = {bnx * dy, di, bnz * dy};
                tri({ax, y0, az}, {bx, y0, bz}, {cx1, y1, cz1}, na, nb, nb, c);
                tri({ax, y0, az}, {cx1, y1, cz1}, {cx0, y1, cz0}, na, nb, na, c);
            }
        }
        cap(ring.size() - 1, n, point, ring.back().first, 1, c);
        if (bottom) cap(0, n, point, ring.front().first, -1, c);
    }

    // An upright box, w wide, d deep, from y0 to y1, its edges barely rounded.
    void box(float cx, float y0, float y1, float cz, float w, float d, Colour c) {
        loft(cx, cz, w, d, 0.004f, {{y0, 0}, {y1, 0}}, c, true, 2);
    }

    // A flat part on a surface facing up at height y: a slot, a button, a groove.
    void top(float cx, float cz, float y, float w, float d, float r, float raise, Colour c) {
        loft(cx, cz, w, d, r, {{y, 0}, {y + raise, std::min(raise * 0.3f, 0.004f)}}, c);
    }

    // The same on the front (facing +z at depth z): (cx, cy) is its middle.
    void front(float cx, float cy, float z, float w, float h, float r, float raise, Colour c) {
        const float x = ox_, y = oy_, zz = oz_;
        const bool f = front_;
        frame(x + cx, y + cy, zz + z, true);
        loft(0, 0, w, h, r, {{0, 0}, {raise, std::min(raise * 0.3f, 0.004f)}}, c);
        frame(x, y, zz, f);
    }

    // A prism along x from x0 to x1 whose cross-section is the convex polygon of (z, y)
    // points: the sloping parts of a body.
    void prismX(float x0, float x1, std::initializer_list<std::pair<float, float>> poly, Colour c) {
        const std::vector<std::pair<float, float>> p(poly);
        float mz = 0, my = 0;
        for (const auto& [z, y] : p) mz += z, my += y;
        mz /= static_cast<float>(p.size()), my /= static_cast<float>(p.size());
        for (size_t i = 0; i < p.size(); ++i) {
            const auto [z0, y0] = p[i];
            const auto [z1, y1] = p[(i + 1) % p.size()];
            float nz = y1 - y0, ny = -(z1 - z0);
            if (nz * ((z0 + z1) / 2 - mz) + ny * ((y0 + y1) / 2 - my) < 0) nz = -nz, ny = -ny;
            const float n[3] = {0, ny, nz};
            tri({x0, y0, z0}, {x1, y0, z0}, {x1, y1, z1}, n, n, n, c);
            tri({x0, y0, z0}, {x1, y1, z1}, {x0, y1, z1}, n, n, n, c);
            const float l[3] = {-1, 0, 0}, r[3] = {1, 0, 0};
            tri({x0, my, mz}, {x0, y0, z0}, {x0, y1, z1}, l, l, l, c);
            tri({x1, my, mz}, {x1, y0, z0}, {x1, y1, z1}, r, r, r, c);
        }
    }

    // A prism along z from z0 to z1 whose cross-section is the convex polygon of (x, y)
    // points: the outline of a cartridge.
    void prismZ(float z0, float z1, std::initializer_list<std::pair<float, float>> poly, Colour c) {
        prismZ(z0, z1, std::vector<std::pair<float, float>>(poly), c);
    }
    void prismZ(float z0, float z1, const std::vector<std::pair<float, float>>& p, Colour c) {
        float mx = 0, my = 0;
        for (const auto& [x, y] : p) mx += x, my += y;
        mx /= static_cast<float>(p.size()), my /= static_cast<float>(p.size());
        for (size_t i = 0; i < p.size(); ++i) {
            const auto [x0, y0] = p[i];
            const auto [x1, y1] = p[(i + 1) % p.size()];
            float nx = y1 - y0, ny = -(x1 - x0);
            if (nx * ((x0 + x1) / 2 - mx) + ny * ((y0 + y1) / 2 - my) < 0) nx = -nx, ny = -ny;
            const float n[3] = {nx, ny, 0};
            tri({x0, y0, z0}, {x0, y0, z1}, {x1, y1, z1}, n, n, n, c);
            tri({x0, y0, z0}, {x1, y1, z1}, {x1, y1, z0}, n, n, n, c);
            const float back[3] = {0, 0, -1}, fwd[3] = {0, 0, 1};
            tri({mx, my, z0}, {x0, y0, z0}, {x1, y1, z0}, back, back, back, c);
            tri({mx, my, z1}, {x0, y0, z1}, {x1, y1, z1}, fwd, fwd, fwd, c);
        }
    }

    // A rectangle of a prism, from (x0, y0) to (x1, y1) and z0 to z1.
    void slab(float x0, float y0, float x1, float y1, float z0, float z1, Colour c) {
        prismZ(z0, z1, {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, c);
    }

private:
    struct P {
        float x, y, z;
    };

    // A fan from the middle of ring k (of n points), facing up or down.
    template <typename Point>
    void cap(size_t k, int n, Point& point, float y, float up, Colour c) {
        const float normal[3] = {0, up, 0};
        std::vector<P> pts(static_cast<size_t>(n));
        P m{0, y, 0};
        for (int i = 0; i < n; ++i) {
            float px, pz, nx, nz;
            point(k, i, &px, &pz, &nx, &nz);
            pts[static_cast<size_t>(i)] = {px, y, pz};
            m.x += px, m.z += pz;
        }
        m.x /= static_cast<float>(n), m.z /= static_cast<float>(n);
        for (size_t i = 0; i < pts.size(); ++i) tri(m, pts[i], pts[(i + 1) % pts.size()], normal, normal, normal, c);
    }

    void tri(P a, P b, P c, const float* na, const float* nb, const float* nc, Colour col) {
        vertex(a, na, col);
        vertex(b, nb, col);
        vertex(c, nc, col);
    }

    void vertex(P p, const float* n, Colour c) {
        float x = p.x, y = p.y, z = p.z, nx = n[0], ny = n[1], nz = n[2];
        if (front_) {
            std::swap(y, z), std::swap(ny, nz);
            y = -y, ny = -ny;
        }
        const float l = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (l > 0) nx /= l, ny /= l, nz /= l;
        out_.insert(out_.end(), {x + ox_, y + oy_, z + oz_, nx, ny, nz, 0, 0, 0, c.r, c.g, c.b});
    }

    std::vector<float>& out_;
    float ox_ = 0, oy_ = 0, oz_ = 0;
    bool front_ = false;
};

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
