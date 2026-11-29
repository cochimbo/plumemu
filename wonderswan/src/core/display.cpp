// The display chip's ports and its lines.
#include "display.h"

#include <cstddef>
#include <cstring>

namespace plumws {

void Display::reset() {
    st_ = State{};
    st_.port[LcdVTotal] = kLines - 1;
    st_.port[LcdVSync] = kLines - 4;
    st_.port[LcdCtrl] = 0x01;
}

uint8_t Display::read(uint8_t port) const {
    if (port == DispMode) return st_.mode;
    if (port == LineCur) return st_.line;
    return port < 0x40 ? st_.port[port] : 0;
}

void Display::write(uint8_t port, uint8_t value) {
    if (port == DispMode) {
        st_.mode = color_ ? value : 0;
        return;
    }
    if (port >= 0x40 || port == LineCur) return;
    // The mono palettes keep three bits of each colour.
    if (port >= MonoPalettes) value &= 0x77;
    st_.port[port] = value;
}

void Display::latchSprites() {
    const uint32_t base = static_cast<uint32_t>(st_.port[SprBase] & (color_ ? 0x3F : 0x1F)) << 9;
    const int first = st_.port[SprFirst] & 0x7F;
    int count = st_.port[SprCount];
    if (count > 128) count = 128;
    st_.spriteCount = static_cast<uint8_t>(count);
    for (int i = 0; i < count; ++i) {
        const uint32_t at = (base + static_cast<uint32_t>(((first + i) & 0x7F) * 4)) & 0xFFFF;
        std::memcpy(&st_.sprites[i * 4], &ram_[at], 4);
    }
}

uint32_t Display::shade(int pool) const {
    // 0 is the LCD's lightest, 15 its darkest.
    const int s = (st_.port[ShadePool + (pool >> 1)] >> ((pool & 1) * 4)) & 0x0F;
    const uint32_t v = static_cast<uint32_t>(255 - s * 17);
    return 0xFF000000u | (v << 16) | (v << 8) | v;
}

uint32_t Display::paletteColor(int palette, int index) const {
    if (colorMode()) {
        const uint32_t at = 0xFE00u + static_cast<uint32_t>(palette * 32 + index * 2);
        const uint16_t c = static_cast<uint16_t>(ram_[at] | (ram_[at + 1] << 8));
        const uint32_t r = (c >> 8) & 0xF, g = (c >> 4) & 0xF, b = c & 0xF;
        return 0xFF000000u | (r * 17 << 16) | (g * 17 << 8) | (b * 17);
    }
    const uint8_t p = st_.port[MonoPalettes + palette * 2 + (index >> 1)];
    return shade((p >> ((index & 1) * 4)) & 7);
}

int Display::tilePixel(int tile, int row, int col) const {
    if (fourBits()) {
        const uint32_t at = 0x4000u + static_cast<uint32_t>(tile) * 32 + static_cast<uint32_t>(row) * 4;
        if (packed()) {
            const uint8_t b = ram_[(at + static_cast<uint32_t>(col >> 1)) & 0xFFFF];
            return (col & 1) ? (b & 0x0F) : (b >> 4);
        }
        int c = 0;
        for (int plane = 0; plane < 4; ++plane) c |= ((ram_[(at + static_cast<uint32_t>(plane)) & 0xFFFF] >> (7 - col)) & 1) << plane;
        return c;
    }
    const uint32_t at = 0x2000u + static_cast<uint32_t>(tile) * 16 + static_cast<uint32_t>(row) * 2;
    return ((ram_[at & 0xFFFF] >> (7 - col)) & 1) | (((ram_[(at + 1) & 0xFFFF] >> (7 - col)) & 1) << 1);
}

void Display::renderLine(int y, plum::VideoFrame& f) {
    using plum::Layer;
    using plum::Pixel;
    using plum::Shade;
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
    const uint8_t* p = st_.port;
    const bool lcd = (p[LcdCtrl] & 0x01) != 0;
    const uint8_t ctrl = lcd ? p[DispCtrl] : 0;
    const bool color = colorMode();
    const uint32_t backdrop = !lcd ? 0xFFFFFFFFu
                              : color ? paletteColor(p[BackColor] >> 4, p[BackColor] & 0x0F)
                                      : shade(p[BackColor] & 7);
    f.backdrop[static_cast<size_t>(y)] = backdrop;
    f.lines[static_cast<size_t>(y)] = {static_cast<int16_t>(-p[Scr2X]), static_cast<int16_t>(-p[Scr1X]), lcd};

    // The sprites on this line, the first 32 of the table; the lower ones in front.
    int16_t spr[kWidth];
    uint16_t sprAttr[kWidth];
    for (int x = 0; x < kWidth; ++x) spr[x] = -1;
    if (ctrl & 0x04) {
        const bool window = (ctrl & 0x08) != 0;
        const int wx0 = p[SprWinX0], wy0 = p[SprWinY0], wx1 = p[SprWinX1], wy1 = p[SprWinY1];
        int found = 0;
        for (int i = 0; i < st_.spriteCount && found < 32; ++i) {
            const uint8_t* s = &st_.sprites[i * 4];
            const uint16_t attr = static_cast<uint16_t>(s[0] | (s[1] << 8));
            const int row = static_cast<uint8_t>(y - s[2]);
            if (row >= 8) continue;
            ++found;
            const int tile = attr & 0x1FF, pal = 8 + ((attr >> 9) & 7);
            const int r = (attr & 0x8000) ? 7 - row : row;
            for (int c = 0; c < 8; ++c) {
                const int x = static_cast<uint8_t>(s[3] + c);
                if (x >= kWidth) continue;
                if (spr[x] >= 0) continue;  // a lower sprite is already there
                if (window) {
                    // Bit 12: shown outside the window, else inside it.
                    const bool inside = x >= wx0 && x <= wx1 && y >= wy0 && y <= wy1;
                    if (inside == ((attr & 0x1000) != 0)) continue;
                }
                const int idx = tilePixel(tile, r, (attr & 0x4000) ? 7 - c : c);
                if (transparent(pal, idx)) continue;
                spr[x] = static_cast<int16_t>(idx | (i << 4));
                sprAttr[x] = attr;
            }
        }
    }

    const int mapMask = color ? 0x0F : 0x07;
    const uint32_t map1 = static_cast<uint32_t>(p[MapBase] & mapMask) << 11;
    const uint32_t map2 = static_cast<uint32_t>((p[MapBase] >> 4) & mapMask) << 11;
    const bool win2 = (ctrl & 0x20) != 0, outside2 = (ctrl & 0x10) != 0;
    const bool inY2 = y >= p[Scr2WinY0] && y <= p[Scr2WinY1];
    // A screen's pixel at x: its colour index (or -1 off), palette and tile.
    auto screen = [&](uint32_t map, int sx, int sy, int x, int* pal, int* tile) {
        const int px = (sx + x) & 0xFF, py = (sy + y) & 0xFF;
        const uint32_t at = (map + static_cast<uint32_t>(((py >> 3) * 32 + (px >> 3)) * 2)) & 0xFFFF;
        const uint16_t e = static_cast<uint16_t>(ram_[at] | (ram_[(at + 1) & 0xFFFF] << 8));
        *tile = (e & 0x1FF) | (color && (e & 0x2000) ? 0x200 : 0);
        *pal = (e >> 9) & 0x0F;
        const int row = (e & 0x8000) ? 7 - (py & 7) : (py & 7);
        const int col = (e & 0x4000) ? 7 - (px & 7) : (px & 7);
        return tilePixel(*tile, row, col);
    };

    for (int x = 0; x < kWidth; ++x) {
        const size_t i = static_cast<size_t>(y) * plum::VideoFrame::kMaxWidth + static_cast<size_t>(x);
        uint32_t top = backdrop;
        Pixel topInfo = Pixel{};
        f.planeB[i] = 0;
        f.planeBInfo[i] = Pixel{};
        f.planeA[i] = 0;
        f.planeAInfo[i] = Pixel{};
        f.sprites[i] = 0;
        f.spriteInfo[i] = Pixel{};
        if (ctrl & 0x01) {
            int pal = 0, tile = 0;
            const int c = screen(map1, p[Scr1X], p[Scr1Y], x, &pal, &tile);
            const Pixel info{static_cast<uint8_t>(pal * 16 + c), Layer::Back, false, Shade::Normal, static_cast<uint16_t>(tile)};
            f.planeBInfo[i] = info;
            if (!transparent(pal, c)) {
                f.planeB[i] = paletteColor(pal, c);
                top = f.planeB[i];
                topInfo = info;
            }
        }
        const bool sprite = spr[x] >= 0;
        const bool sprFront = sprite && (sprAttr[x] & 0x2000);
        uint32_t sprColor = 0;
        Pixel sprInfo = Pixel{};
        if (sprite) {
            const int idx = spr[x] & 0x0F, pal = 8 + ((sprAttr[x] >> 9) & 7);
            sprColor = paletteColor(pal, idx);
            sprInfo = Pixel{static_cast<uint8_t>(pal * 16 + idx), Layer::Sprite, sprFront, Shade::Normal, static_cast<uint16_t>(spr[x] >> 4)};
            f.sprites[i] = sprColor;
            f.spriteInfo[i] = sprInfo;
            if (!sprFront) top = sprColor, topInfo = sprInfo;
        }
        if (ctrl & 0x02) {
            bool shown = true;
            if (win2) {
                const bool inside = inY2 && x >= p[Scr2WinX0] && x <= p[Scr2WinX1];
                shown = outside2 ? !inside : inside;
            }
            if (shown) {
                int pal = 0, tile = 0;
                const int c = screen(map2, p[Scr2X], p[Scr2Y], x, &pal, &tile);
                const Pixel info{static_cast<uint8_t>(pal * 16 + c), Layer::Front, false, Shade::Normal, static_cast<uint16_t>(tile)};
                f.planeAInfo[i] = info;
                if (!transparent(pal, c)) {
                    f.planeA[i] = paletteColor(pal, c);
                    top = f.planeA[i];
                    topInfo = info;
                }
            }
        }
        if (sprFront) top = sprColor, topInfo = sprInfo;
        f.rgba[i] = top;
        f.info[i] = topInfo;
    }
}

}  // namespace plumws
