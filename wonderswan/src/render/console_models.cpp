#include "console_models.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <utility>

namespace plumws {

namespace {

constexpr float kPi = 3.14159265f;

struct Colour {
    float r, g, b;
};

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
        const std::vector<std::pair<float, float>> p(poly);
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
