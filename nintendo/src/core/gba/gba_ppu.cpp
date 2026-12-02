#include "gba_ppu.h"

#include <algorithm>

namespace plumnin::gba {

using plum::Layer;
using plum::Pixel;
using plum::VideoFrame;

namespace {

// The sprites' sizes, by shape (square, wide, tall) and size.
const uint8_t kObjWidth[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
const uint8_t kObjHeight[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};

uint32_t toRgb(uint16_t c) {
    const uint32_t r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    return 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
}

int32_t signExtend28(uint32_t v) { return static_cast<int32_t>(v << 4) >> 4; }

}  // namespace

void Ppu::reset() {
    vram.fill(0);
    palette.fill(0);
    oam.fill(0);
    io_.fill(0);
    io_[0] = 0x80;
    // The rotated backgrounds start unscaled.
    io_[0x21] = io_[0x27] = io_[0x31] = io_[0x37] = 0x01;
    refX_[0] = refX_[1] = refY_[0] = refY_[1] = 0;
}

uint8_t Ppu::read(uint32_t offset) const {
    // Only some of them can be read back: the rest give what is on the bus (0 here).
    if (offset < 0x04 || (offset >= 0x08 && offset < 0x10) || (offset >= 0x48 && offset < 0x4C) ||
        (offset >= 0x50 && offset < 0x54))
        return io_[offset];
    return 0;
}

void Ppu::write(uint32_t offset, uint8_t value) {
    if (offset >= io_.size()) return;
    io_[offset] = value;
    auto word = [&](uint32_t at) {
        return static_cast<uint32_t>(io_[at] | io_[at + 1] << 8 | io_[at + 2] << 16 | io_[at + 3] << 24);
    };
    if (offset >= 0x28 && offset < 0x2C) refX_[0] = signExtend28(word(0x28));
    else if (offset >= 0x2C && offset < 0x30) refY_[0] = signExtend28(word(0x2C));
    else if (offset >= 0x38 && offset < 0x3C) refX_[1] = signExtend28(word(0x38));
    else if (offset >= 0x3C && offset < 0x40) refY_[1] = signExtend28(word(0x3C));
}

void Ppu::vblank() {
    refX_[0] = signExtend28(static_cast<uint32_t>(reg16(0x28) | reg16(0x2A) << 16));
    refY_[0] = signExtend28(static_cast<uint32_t>(reg16(0x2C) | reg16(0x2E) << 16));
    refX_[1] = signExtend28(static_cast<uint32_t>(reg16(0x38) | reg16(0x3A) << 16));
    refY_[1] = signExtend28(static_cast<uint32_t>(reg16(0x3C) | reg16(0x3E) << 16));
}

void Ppu::textLine(int bg, int y) {
    uint16_t* out = bgLine_[bg];
    const uint16_t cnt = reg16(0x08 + static_cast<uint32_t>(bg) * 2);
    const int hofs = reg16(0x10 + static_cast<uint32_t>(bg) * 4) & 0x1FF;
    const int vofs = reg16(0x12 + static_cast<uint32_t>(bg) * 4) & 0x1FF;
    const uint32_t charBase = (cnt >> 2 & 3) * 0x4000u, screenBase = (cnt >> 8 & 31) * 0x800u;
    const bool color256 = cnt & 0x80;
    const int wTiles = (cnt & 0x4000) ? 64 : 32, hTiles = (cnt & 0x8000) ? 64 : 32;
    const uint16_t mosaic = reg16(0x4C);
    const int mh = (cnt & 0x40) ? (mosaic & 15) + 1 : 1, mv = (cnt & 0x40) ? (mosaic >> 4 & 15) + 1 : 1;
    const int line = y - y % mv;
    const int yy = (line + vofs) & (hTiles * 8 - 1);
    const int ty = yy >> 3;
    for (int x = 0; x < kScreenWidth; ++x) {
        const int sx = x - x % mh;
        const int xx = (sx + hofs) & (wTiles * 8 - 1);
        const int tx = xx >> 3;
        const uint32_t block = static_cast<uint32_t>((tx >> 5) + (ty >> 5) * (wTiles >> 5));
        const uint32_t at = (screenBase + block * 0x800u + static_cast<uint32_t>((ty & 31) * 32 + (tx & 31)) * 2) & 0xFFFF;
        const uint16_t entry = static_cast<uint16_t>(vram[at] | vram[at + 1] << 8);
        const uint32_t tile = entry & 0x3FF;
        int px = xx & 7, py = yy & 7;
        if (entry & 0x400) px = 7 - px;
        if (entry & 0x800) py = 7 - py;
        uint16_t c = kClear;
        if (color256) {
            const uint32_t a = charBase + tile * 64 + static_cast<uint32_t>(py * 8 + px);
            const uint8_t idx = a < 0x10000 ? vram[a] : 0;
            if (idx) c = paletteColor(idx) & 0x7FFF;
        } else {
            const uint32_t a = charBase + tile * 32 + static_cast<uint32_t>(py * 4 + px / 2);
            const uint8_t b = a < 0x10000 ? vram[a] : 0;
            const int idx = (px & 1) ? b >> 4 : b & 15;
            if (idx) c = paletteColor((entry >> 12) * 16 + idx) & 0x7FFF;
        }
        out[x] = c;
    }
}

void Ppu::affineLine(int bg) {
    uint16_t* out = bgLine_[bg];
    const int i = bg - 2;
    const uint16_t cnt = reg16(0x08 + static_cast<uint32_t>(bg) * 2);
    const int32_t pa = static_cast<int16_t>(reg16(0x20 + static_cast<uint32_t>(i) * 0x10));
    const int32_t pc = static_cast<int16_t>(reg16(0x24 + static_cast<uint32_t>(i) * 0x10));
    const uint32_t charBase = (cnt >> 2 & 3) * 0x4000u, screenBase = (cnt >> 8 & 31) * 0x800u;
    const int size = 128 << (cnt >> 14);
    const bool wrap = cnt & 0x2000;
    const int mh = (cnt & 0x40) ? (reg16(0x4C) & 15) + 1 : 1;
    for (int x = 0; x < kScreenWidth; ++x) {
        const int sx = x - x % mh;
        int tx = (refX_[i] + pa * sx) >> 8, ty = (refY_[i] + pc * sx) >> 8;
        uint16_t c = kClear;
        if (wrap) {
            tx &= size - 1;
            ty &= size - 1;
        }
        if (tx >= 0 && ty >= 0 && tx < size && ty < size) {
            const uint32_t m = (screenBase + static_cast<uint32_t>((ty >> 3) * (size >> 3) + (tx >> 3))) & 0xFFFF;
            const uint32_t a = charBase + vram[m] * 64u + static_cast<uint32_t>((ty & 7) * 8 + (tx & 7));
            const uint8_t idx = a < 0x10000 ? vram[a] : 0;
            if (idx) c = paletteColor(idx) & 0x7FFF;
        }
        out[x] = c;
    }
}

void Ppu::bitmapLine(int mode, int bg) {
    uint16_t* out = bgLine_[bg];
    const int32_t pa = static_cast<int16_t>(reg16(0x20)), pc = static_cast<int16_t>(reg16(0x24));
    const uint32_t page = (mode != 3 && (dispcnt() & 0x10)) ? 0xA000 : 0;
    const int w = mode == 5 ? 160 : 240, h = mode == 5 ? 128 : 160;
    const uint16_t cnt = reg16(0x0C);
    const int mh = (cnt & 0x40) ? (reg16(0x4C) & 15) + 1 : 1;
    for (int x = 0; x < kScreenWidth; ++x) {
        const int sx = x - x % mh;
        const int tx = (refX_[0] + pa * sx) >> 8, ty = (refY_[0] + pc * sx) >> 8;
        uint16_t c = kClear;
        if (tx >= 0 && ty >= 0 && tx < w && ty < h) {
            if (mode == 4) {
                const uint8_t idx = vram[page + static_cast<uint32_t>(ty * w + tx)];
                if (idx) c = paletteColor(idx) & 0x7FFF;
            } else {
                const uint32_t a = page + static_cast<uint32_t>(ty * w + tx) * 2;
                c = static_cast<uint16_t>(vram[a] | vram[a + 1] << 8) & 0x7FFF;
            }
        }
        out[x] = c;
    }
}

void Ppu::spriteLine(int y) {
    std::fill(std::begin(objLine_), std::end(objLine_), kClear);
    std::fill(std::begin(objWindow_), std::end(objWindow_), false);
    std::fill(std::begin(objSemi_), std::end(objSemi_), false);
    const uint16_t disp = dispcnt();
    if (!(disp & 0x1000)) return;
    const bool oneDimensional = disp & 0x40, bitmap = (disp & 7) >= 3;
    const uint16_t mosaic = reg16(0x4C);
    const int mh = (mosaic >> 8 & 15) + 1, mv = (mosaic >> 12 & 15) + 1;
    auto oam16 = [&](int i) { return static_cast<uint16_t>(oam[static_cast<size_t>(i) * 2] | oam[static_cast<size_t>(i) * 2 + 1] << 8); };
    for (int n = 0; n < 128; ++n) {
        const uint16_t a0 = oam16(n * 4), a1 = oam16(n * 4 + 1), a2 = oam16(n * 4 + 2);
        const bool affine = a0 & 0x100;
        if (!affine && (a0 & 0x200)) continue;
        const int mode = a0 >> 10 & 3;
        const int shape = a0 >> 14;
        if (mode == 3 || shape == 3) continue;
        const int w = kObjWidth[shape][a1 >> 14], h = kObjHeight[shape][a1 >> 14];
        const bool twice = affine && (a0 & 0x200);
        const int bw = twice ? w * 2 : w, bh = twice ? h * 2 : h;
        const bool objMosaic = a0 & 0x1000;
        int dy = (y - (a0 & 0xFF)) & 0xFF;
        if (dy >= bh) continue;
        if (objMosaic) {
            const int my = (y - y % mv - (a0 & 0xFF)) & 0xFF;
            if (my < bh) dy = my;
        }
        int sx = a1 & 0x1FF;
        if (sx >= 240) sx -= 512;
        const bool color256 = a0 & 0x2000;
        const uint32_t tile = a2 & 0x3FF;
        if (bitmap && tile < 512) continue;
        const int prio = a2 >> 10 & 3, bank = a2 >> 12;
        int32_t pa = 0x100, pb = 0, pc = 0, pd = 0x100;
        if (affine) {
            const int p = a1 >> 9 & 31;
            pa = static_cast<int16_t>(oam16(p * 16 + 3));
            pb = static_cast<int16_t>(oam16(p * 16 + 7));
            pc = static_cast<int16_t>(oam16(p * 16 + 11));
            pd = static_cast<int16_t>(oam16(p * 16 + 15));
        }
        const int rowTiles = oneDimensional ? (color256 ? w / 4 : w / 8) : 32;
        for (int px = 0; px < bw; ++px) {
            const int x = sx + px;
            if (x < 0 || x >= kScreenWidth) continue;
            int qx = px;
            if (objMosaic) qx = std::max(0, (x - x % mh) - sx);
            int tx, ty;
            if (affine) {
                const int ix = qx - bw / 2, iy = dy - bh / 2;
                tx = ((pa * ix + pb * iy) >> 8) + w / 2;
                ty = ((pc * ix + pd * iy) >> 8) + h / 2;
                if (tx < 0 || ty < 0 || tx >= w || ty >= h) continue;
            } else {
                tx = (a1 & 0x1000) ? w - 1 - qx : qx;
                ty = (a1 & 0x2000) ? h - 1 - dy : dy;
            }
            uint16_t c;
            int idx;
            if (color256) {
                const uint32_t t = (oneDimensional ? tile : (tile & ~1u)) + static_cast<uint32_t>((ty >> 3) * rowTiles + (tx >> 3) * 2);
                idx = vram[0x10000 + (t & 0x3FF) * 32 + static_cast<uint32_t>((ty & 7) * 8 + (tx & 7))];
                c = paletteColor(256 + idx);
            } else {
                const uint32_t t = tile + static_cast<uint32_t>((ty >> 3) * rowTiles + (tx >> 3));
                const uint8_t b = vram[0x10000 + (t & 0x3FF) * 32 + static_cast<uint32_t>((ty & 7) * 4 + (tx & 7) / 2)];
                idx = (tx & 1) ? b >> 4 : b & 15;
                c = paletteColor(256 + bank * 16 + idx);
            }
            if (!idx) continue;
            if (mode == 2) {
                objWindow_[x] = true;
                continue;
            }
            if (objLine_[x] != kClear && objPriority_[x] <= prio) continue;
            objLine_[x] = c & 0x7FFF;
            objPriority_[x] = static_cast<uint8_t>(prio);
            objSemi_[x] = mode == 1;
            objNumber_[x] = static_cast<uint8_t>(n);
        }
    }
}

// Which plane each background makes, 2 bits each (kPlaneFront, kPlaneBack, kPlaneNone):
// the level is the backgrounds that scroll together (the most of them that share a scroll;
// among lone ones, not one blended over the rest, not one that stays at 0,0 like a status
// bar, not the backmost, which is the sky, but the frontmost of what is left), the back
// plane what is behind it, and what is over it is neither: a status bar, a cloud's shadow.
int Ppu::scenery(const bool on[4], const bool affine[4], const int prio[4], int backBg) const {
    if (backBg < 0) return 0;
    int key[4];
    for (int b = 0; b < 4; ++b)
        key[b] = affine[b] ? -1 - b : (reg16(0x10 + static_cast<uint32_t>(b) * 4) & 0x1FF) | (reg16(0x12 + static_cast<uint32_t>(b) * 4) & 0x1FF) << 9;
    int size[4] = {};
    for (int b = 0; b < 4; ++b)
        for (int o = 0; o < 4; ++o)
            if (on[b] && on[o] && key[o] == key[b]) ++size[b];
    const uint16_t bldcnt = reg16(0x50);
    bool cand[4];
    int most = 0;
    for (int b = 0; b < 4; ++b) most = std::max(most, on[b] ? size[b] : 0);
    for (int b = 0; b < 4; ++b) cand[b] = on[b] && size[b] == most;
    auto keep = [&](auto drop) {
        bool left = false;
        for (int b = 0; b < 4; ++b) left = left || (cand[b] && !drop(b));
        if (left)
            for (int b = 0; b < 4; ++b) cand[b] = cand[b] && !drop(b);
    };
    const bool blending = (bldcnt >> 6 & 3) == 1;
    keep([&](int b) { return blending && (bldcnt & (1 << b)); });
    keep([&](int b) { return key[b] == 0; });
    keep([&](int b) { return key[b] == key[backBg]; });
    int main = -1;
    for (int b = 0; b < 4; ++b)
        if (cand[b] && (main < 0 || prio[b] < prio[main])) main = b;
    if (main < 0) return 0;
    // The backmost of the level's backgrounds: what is behind it is the back plane.
    int last = 0;
    for (int b = 0; b < 4; ++b)
        if (on[b] && key[b] == key[main]) last = std::max(last, prio[b] * 4 + b);
    int planes = 0;
    for (int b = 0; b < 4; ++b) {
        if (!on[b]) continue;
        const int plane = key[b] == key[main] ? kPlaneFront : prio[b] * 4 + b > last ? kPlaneBack : kPlaneNone;
        planes |= plane << (b * 2);
    }
    return planes;
}

void Ppu::renderLine(int y) {
    const uint16_t disp = dispcnt();
    const int mode = disp & 7;
    if (drawing_ && frame_) {
        VideoFrame& f = *frame_;
        f.width = kScreenWidth;
        f.height = kScreenHeight;
        f.wideLeft = f.wideRight = 0;
        f.aspectLines = kScreenHeight;
        f.screenAspect = 1.5f;
        f.interlaced = false;
        f.oneBackground = false;
        const size_t row = static_cast<size_t>(y) * VideoFrame::kMaxWidth;
        if (disp & 0x80) {  // forced blank: white
            f.backdrop[static_cast<size_t>(y)] = 0xFFFFFFFF;
            f.lines[static_cast<size_t>(y)] = {0, 0, false};
            for (int x = 0; x < kScreenWidth; ++x) {
                const size_t i = row + static_cast<size_t>(x);
                f.rgba[i] = 0xFFFFFFFF;
                f.info[i] = Pixel{};
                f.planeB[i] = f.planeA[i] = f.sprites[i] = 0;
                f.planeBInfo[i] = f.planeAInfo[i] = f.spriteInfo[i] = Pixel{};
            }
        } else {
            bool on[4] = {};
            bool isAffine[4] = {};
            switch (mode) {
                case 0: on[0] = on[1] = on[2] = on[3] = true; break;
                case 1: on[0] = on[1] = on[2] = isAffine[2] = true; break;
                case 2: on[2] = on[3] = isAffine[2] = isAffine[3] = true; break;
                case 3:
                case 4:
                case 5: on[2] = true; break;
                default: break;
            }
            for (int b = 0; b < 4; ++b) {
                on[b] = on[b] && (disp & (0x100 << b));
                if (!on[b]) continue;
                if (mode >= 3) bitmapLine(mode, b);
                else if (isAffine[b]) affineLine(b);
                else textLine(b, y);
            }
            spriteLine(y);
            int prio[4];
            int backBg = -1;
            for (int b = 0; b < 4; ++b) {
                prio[b] = reg16(0x08 + static_cast<uint32_t>(b) * 2) & 3;
                if (on[b] && (backBg < 0 || prio[b] > prio[backBg] || (prio[b] == prio[backBg] && b > backBg))) backBg = b;
            }
            const int planeOf = scenery(on, isAffine, prio, backBg);
            // The windows: which layers and effects each pixel lets through.
            const bool win0 = disp & 0x2000, win1 = disp & 0x4000, objWin = disp & 0x8000;
            const uint16_t winIn = reg16(0x48), winOut = reg16(0x4A);
            // A window is a flag set at its first column (line) and cleared at its last: one
            // whose end comes before its start wraps around the screen.
            auto span = [](int v, int from, int to) { return from <= to ? (v >= from && v < to) : (v >= from || v < to); };
            auto inside = [&](int w, int x) {
                const uint16_t hr = reg16(0x40 + static_cast<uint32_t>(w) * 2), vr = reg16(0x44 + static_cast<uint32_t>(w) * 2);
                return span(x, hr >> 8, hr & 0xFF) && span(y, vr >> 8, vr & 0xFF);
            };
            const uint16_t bldcnt = reg16(0x50), bldalpha = reg16(0x52);
            const int effect = bldcnt >> 6 & 3;
            const int eva = std::min(16, bldalpha & 31), evb = std::min(16, bldalpha >> 8 & 31);
            const int evy = std::min(16, reg16(0x54) & 31);
            const uint16_t backdrop = paletteColor(0) & 0x7FFF;
            f.backdrop[static_cast<size_t>(y)] = toRgb(backdrop);
            f.lines[static_cast<size_t>(y)] = {0, 0, true};
            for (int x = 0; x < kScreenWidth; ++x) {
                int mask = 0x3F;
                if (win0 || win1 || objWin) {
                    if (win0 && inside(0, x)) mask = winIn & 0x3F;
                    else if (win1 && inside(1, x)) mask = winIn >> 8 & 0x3F;
                    else if (objWin && objWindow_[x]) mask = winOut >> 8 & 0x3F;
                    else mask = winOut & 0x3F;
                }
                // The two layers on top: 0-3 backgrounds, 4 sprites, 5 the backdrop.
                int top = 5, second = 5;
                uint16_t topC = backdrop, secondC = backdrop;
                int found = 0;
                for (int p = 0; p < 4 && found < 2; ++p) {
                    if ((mask & 0x10) && objLine_[x] != kClear && objPriority_[x] == p) {
                        if (found == 0) top = 4, topC = objLine_[x];
                        else second = 4, secondC = objLine_[x];
                        ++found;
                    }
                    for (int b = 0; b < 4 && found < 2; ++b) {
                        if (!on[b] || prio[b] != p || !(mask & (1 << b)) || bgLine_[b][x] == kClear) continue;
                        if (found == 0) top = b, topC = bgLine_[b][x];
                        else second = b, secondC = bgLine_[b][x];
                        ++found;
                    }
                }
                uint16_t c = topC;
                const bool firstTarget = bldcnt & (1 << top), secondTarget = bldcnt & (0x100 << second);
                auto blend = [&](uint16_t a, uint16_t b) {
                    int out = 0;
                    for (int s = 0; s < 15; s += 5) {
                        const int v = std::min(31, ((a >> s & 31) * eva + (b >> s & 31) * evb) >> 4);
                        out |= v << s;
                    }
                    return static_cast<uint16_t>(out);
                };
                if (top == 4 && objSemi_[x] && secondTarget) {
                    c = blend(topC, secondC);
                } else if ((mask & 0x20) && firstTarget) {
                    if (effect == 1 && secondTarget) {
                        c = blend(topC, secondC);
                    } else if (effect == 2 || effect == 3) {
                        int out = 0;
                        for (int s = 0; s < 15; s += 5) {
                            const int v = topC >> s & 31;
                            out |= (effect == 2 ? v + ((31 - v) * evy >> 4) : v - (v * evy >> 4)) << s;
                        }
                        c = static_cast<uint16_t>(out);
                    }
                }
                const size_t i = row + static_cast<size_t>(x);
                f.rgba[i] = toRgb(c);
                const Layer layer = top == 5 ? Layer::Backdrop : top == 4 ? Layer::Sprite : top == backBg ? Layer::Back : Layer::Front;
                f.info[i] = Pixel{static_cast<uint8_t>(top == 5 ? 0 : 1), layer, false, plum::Shade::Normal,
                                  static_cast<uint16_t>(top == 4 ? objNumber_[x] : 0)};
                // The planes the 3D view and the level maps pull apart: the scenery that scrolls
                // with the level in front, what is behind it at the back, the sprites; neither
                // a layer over it that stays put (the hearts, the rupees) or drifts on its own (a
                // cloud's shadow), which only the picture has (scenery()).
                uint16_t back = kClear, front = kClear;
                for (int p = 0; p < 4; ++p)
                    for (int b = 0; b < 4; ++b) {
                        if (!on[b] || prio[b] != p || !(mask & (1 << b)) || bgLine_[b][x] == kClear) continue;
                        const int plane = planeOf >> (b * 2) & 3;
                        if (plane == kPlaneFront && front == kClear) front = bgLine_[b][x];
                        else if (plane == kPlaneBack && back == kClear) back = bgLine_[b][x];
                    }
                f.planeB[i] = back == kClear ? 0 : toRgb(back);
                f.planeBInfo[i] = back == kClear ? Pixel{} : Pixel{1, Layer::Back, false, plum::Shade::Normal, 0};
                f.planeA[i] = front == kClear ? 0 : toRgb(front);
                f.planeAInfo[i] = front == kClear ? Pixel{} : Pixel{1, Layer::Front, false, plum::Shade::Normal, 0};
                const bool obj = (mask & 0x10) && objLine_[x] != kClear;
                f.sprites[i] = obj ? toRgb(objLine_[x]) : 0;
                f.spriteInfo[i] = obj ? Pixel{1, Layer::Sprite, false, plum::Shade::Normal, objNumber_[x]} : Pixel{};
            }
        }
    }
    // The rotated backgrounds move down a line.
    for (int i = 0; i < 2; ++i) {
        refX_[i] += static_cast<int16_t>(reg16(0x22 + static_cast<uint32_t>(i) * 0x10));
        refY_[i] += static_cast<int16_t>(reg16(0x26 + static_cast<uint32_t>(i) * 0x10));
    }
}

}  // namespace plumnin::gba
