// The K2GE's registers and its lines. The picture is drawn as the chip composes it: a
// window with a colour outside it and the background colour inside, the back scroll
// plane (depth 3), the front one (depth 5) and the sprites at depths 2, 4 and 6, the
// deepest pixel winning (an earlier sprite over a later one at the same depth).
#include "k2ge.h"

#include <cstddef>
#include <cstring>

namespace plumngp {

namespace {
// Registers (offsets from 0x8000).
constexpr int kIntCtrl = 0x0000, kWinX = 0x0002, kWinY = 0x0003, kWinW = 0x0004, kWinH = 0x0005;
constexpr int kRasterH = 0x0008, kRasterV = 0x0009, kStatus = 0x0010, kCtrl2D = 0x0012;
constexpr int kSprScrollX = 0x0020, kSprScrollY = 0x0021, kPlanes = 0x0030;
constexpr int kScroll1X = 0x0032, kScroll1Y = 0x0033, kScroll2X = 0x0034, kScroll2Y = 0x0035;
constexpr int kMonoSprPal = 0x0100, kMonoPal1 = 0x0108, kMonoPal2 = 0x0110, kBgColor = 0x0118;
constexpr int kPalSprites = 0x0200, kPalPlane1 = 0x0280, kPalPlane2 = 0x0300;
constexpr int kPalBg = 0x03E0, kPalWindow = 0x03F0;
constexpr int kReset = 0x07E0, kMode = 0x07E2;
constexpr int kSprites = 0x0800, kSprPalettes = 0x0C00, kMap1 = 0x1000, kMap2 = 0x1800;

constexpr uint32_t rgb12(uint16_t c) {
    const uint32_t r = c & 0xF, g = (c >> 4) & 0xF, b = (c >> 8) & 0xF;
    return 0xFF000000u | (r * 17) << 16 | (g * 17) << 8 | (b * 17);
}
}  // namespace

void K2ge::reset() {
    std::memset(vram_, 0, sizeof vram_);
    vram_[kWinW] = 0xFF;
    vram_[kWinH] = 0xFF;
    vram_[0x0006] = 0xC6;
    vram_[kBgColor] = 0x07;
    for (int i = 0; i < 0x18; ++i) vram_[kMonoSprPal + i] = 0x07;
    line_ = 0;
    vblank_ = false;
}

void K2ge::bootAs(bool color) {
    vram_[kIntCtrl] = 0xC0;
    vram_[kWinX] = 0;
    vram_[kWinY] = 0;
    vram_[kWinW] = 0xFF;
    vram_[kWinH] = 0xFF;
    vram_[0x0006] = 0xC6;
    vram_[kBgColor] = 0x80;
    vram_[kPalBg] = 0xFF;
    vram_[kPalBg + 1] = 0x0F;
    vram_[kPalWindow] = 0xFF;
    vram_[kPalWindow + 1] = 0x0F;
    vram_[0x0400] = 0xFF;  // LED control
    vram_[0x0402] = 0x80;  // LED flash cycle
    vram_[kMode] = color ? 0x00 : 0x80;
}

uint8_t K2ge::read(uint32_t address) const {
    const int a = static_cast<int>(address & 0x3FFF);
    switch (a) {
    case kRasterH: return 0;  // the dot within the line; games only wait on the line
    case kRasterV: return line_;
    case kStatus: return vblank_ ? 0x40 : 0x00;
    default: return vram_[a];
    }
}

void K2ge::write(uint32_t address, uint8_t value) {
    const int a = static_cast<int>(address & 0x3FFF);
    if (a >= kSprPalettes && a < kSprPalettes + 0x40) {
        vram_[a] = value & 0x0F;
        return;
    }
    if (a >= kMonoSprPal && a < kMonoSprPal + 0x18) {
        if (a & 3) vram_[a] = value & 0x07;  // entry 0 of each is transparent
        return;
    }
    switch (a) {
    case kIntCtrl: vram_[a] = value & 0xC0; return;
    case kRasterH:
    case kRasterV:
    case kStatus: return;
    case kCtrl2D: vram_[a] = value & 0x87; return;
    case kPlanes: vram_[a] = value & 0x80; return;
    case kBgColor: vram_[a] = value & 0xC7; return;
    case kReset: return;  // 0x52 resets the chip; the BIOS-less games never need it
    case kMode: vram_[a] = value & 0x80; return;
    default: vram_[a] = value; return;
    }
}

uint32_t K2ge::color(int index) const {
    const int at = kPalSprites + index * 2;
    return rgb12(static_cast<uint16_t>(vram_[at] | vram_[at + 1] << 8));
}

uint32_t K2ge::grey(int shade) const {
    const uint32_t v = static_cast<uint32_t>((15 - (shade & 7) * 2) * 17);
    return 0xFF000000u | v << 16 | v << 8 | v;
}

void K2ge::renderLine(int y, plum::VideoFrame& f) const {
    using plum::Layer;
    using plum::Pixel;
    using plum::Shade;
    using plum::VideoFrame;
    if (y == 0) {
        f.width = kWidth;
        f.height = kHeight;
        f.aspectLines = kHeight;
        f.screenAspect = static_cast<float>(kWidth) / kHeight;
        f.oneBackground = false;
        f.interlaced = false;
        f.wideLeft = f.wideRight = 0;
    }
    if (y < 0 || y >= kHeight) return;

    const bool mono = monoMode();
    const bool negative = (vram_[kCtrl2D] & 0x80) != 0;
    const auto neg = [&](uint32_t c) { return negative ? (c ^ 0x00FFFFFFu) : c; };
    const int winX = vram_[kWinX], winY = vram_[kWinY];
    const int winR = winX + vram_[kWinW] < kWidth ? winX + vram_[kWinW] : kWidth;
    const bool inWinY = y >= winY && y < winY + vram_[kWinH];
    const int oowc = vram_[kCtrl2D] & 7;
    const uint32_t outside = neg(mono ? grey(oowc) : color(kPalWindow / 2 - kPalSprites / 2 + oowc));
    uint32_t background;
    if (mono) {
        const uint8_t bgc = vram_[kBgColor];
        background = neg((bgc & 0xC0) == 0x80 ? grey(bgc & 7) : 0xFFFFFFFFu);
    } else {
        background = neg(color(kPalBg / 2 - kPalSprites / 2 + (vram_[kBgColor] & 7)));
    }
    f.backdrop[static_cast<size_t>(y)] = background;
    f.lines[static_cast<size_t>(y)] = {static_cast<int16_t>(-vram_[kScroll1X]), static_cast<int16_t>(-vram_[kScroll2X]), true};

    // Each layer's pixel at each column: its colour, its depth (0 none) and its info.
    struct Dot {
        uint32_t c;
        uint8_t depth;
        Pixel info;
    };
    Dot back[kWidth], front[kWidth], spr[kWidth];
    for (int x = 0; x < kWidth; ++x) back[x] = front[x] = spr[x] = Dot{0, 0, Pixel{}};

    // A colour of a palette of a layer: `kind` 0 sprites, 1 plane 1, 2 plane 2.
    const auto shade = [&](int kind, int pal, int idx) -> uint32_t {
        if (mono) return grey(vram_[kMonoSprPal + kind * 8 + (pal ? 4 : 0) + idx]);
        return color(kind * 64 + pal * 4 + idx);
    };

    if (inWinY) {
        const bool swap = (vram_[kPlanes] & 0x80) != 0;
        // A scroll plane into `out` (plane 1's map at 0x9000, plane 2's at 0x9800).
        const auto plane = [&](int which, Dot* out, uint8_t depth, Layer layer) {
            const int map = which == 1 ? kMap1 : kMap2;
            const int sx = vram_[which == 1 ? kScroll1X : kScroll2X];
            const int line = (y + vram_[which == 1 ? kScroll1Y : kScroll2Y]) & 0xFF;
            for (int x = winX; x < winR; ++x) {
                const int px = (x + sx) & 0xFF;
                const int at = map + ((line >> 3) * 32 + (px >> 3)) * 2;
                const uint16_t e = static_cast<uint16_t>(vram_[at] | vram_[at + 1] << 8);
                const int tile = e & 0x1FF;
                const int row = (e & 0x4000) ? 7 - (line & 7) : (line & 7);
                const int col = (e & 0x8000) ? 7 - (px & 7) : (px & 7);
                const int idx = tilePixel(tile, row, col);
                if (idx == 0) continue;
                const int pal = mono ? ((e & 0x2000) ? 1 : 0) : (e >> 9) & 0x0F;
                out[x] = Dot{neg(shade(which, pal, idx)), depth,
                             Pixel{static_cast<uint8_t>(pal * 16 + idx), layer, false, Shade::Normal, static_cast<uint16_t>(tile)}};
            }
        };
        plane(swap ? 1 : 2, back, 3, Layer::Back);
        plane(swap ? 2 : 1, front, 5, Layer::Front);

        // The sprites: each placed after the one before when it chains, then scrolled.
        int lastX = 0, lastY = 0;
        for (int s = 0; s < 64; ++s) {
            const uint8_t* e = &vram_[kSprites + s * 4];
            const uint16_t attr = static_cast<uint16_t>(e[0] | e[1] << 8);
            int sx = e[2], sy = e[3];
            if (attr & 0x0400) sx += lastX;
            if (attr & 0x0200) sy += lastY;
            lastX = sx;
            lastY = sy;
            const int prio = (attr >> 11) & 3;
            if (prio == 0) continue;
            sx = (sx + vram_[kSprScrollX]) & 0xFF;
            sy = (sy + vram_[kSprScrollY]) & 0xFF;
            if (sx > 248) sx -= 256;
            if (sy > 248) sy -= 256;
            if (y < sy || y > sy + 7) continue;
            const int row = (attr & 0x4000) ? 7 - (y - sy) : (y - sy);
            const int tile = attr & 0x1FF;
            const int pal = mono ? ((attr & 0x2000) ? 1 : 0) : vram_[kSprPalettes + s] & 0x0F;
            const uint8_t depth = static_cast<uint8_t>(prio * 2);
            for (int c = 0; c < 8; ++c) {
                const int x = sx + c;
                if (x < winX || x >= winR) continue;
                if (spr[x].depth >= depth) continue;  // an earlier sprite at this depth stays
                const int idx = tilePixel(tile, row, (attr & 0x8000) ? 7 - c : c);
                if (idx == 0) continue;
                spr[x] = Dot{neg(shade(0, pal, idx)), depth,
                             Pixel{static_cast<uint8_t>(pal * 16 + idx), Layer::Sprite, prio == 3, Shade::Normal, static_cast<uint16_t>(s)}};
            }
        }
    }

    for (int x = 0; x < kWidth; ++x) {
        const size_t i = static_cast<size_t>(y) * VideoFrame::kMaxWidth + static_cast<size_t>(x);
        const bool inside = inWinY && x >= winX && x < winR;
        uint32_t top = inside ? background : outside;
        Pixel topInfo = Pixel{};
        uint8_t depth = 0;
        for (const Dot* d : {&back[x], &front[x], &spr[x]}) {
            if (d->depth > depth) {
                depth = d->depth;
                top = d->c;
                topInfo = d->info;
            }
        }
        f.rgba[i] = top;
        f.info[i] = topInfo;
        f.planeB[i] = back[x].depth ? back[x].c : 0;
        f.planeBInfo[i] = back[x].info;
        f.planeA[i] = front[x].depth ? front[x].c : 0;
        f.planeAInfo[i] = front[x].info;
        f.sprites[i] = spr[x].depth ? spr[x].c : 0;
        f.spriteInfo[i] = spr[x].info;
    }
}

}  // namespace plumngp
