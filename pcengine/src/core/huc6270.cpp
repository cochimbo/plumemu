#include "huc6270.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "huc6260.h"

namespace plumpce {

namespace {

// The registers by number.
enum Reg : uint8_t {
    MAWR = 0x00, MARR = 0x01, VRR = 0x02, CR = 0x05, RCR = 0x06, BXR = 0x07, BYR = 0x08, MWR = 0x09,
    HSR = 0x0A, HDR = 0x0B, VPR = 0x0C, VDW = 0x0D, VCR = 0x0E, DCR = 0x0F, SOUR = 0x10, DESR = 0x11,
    LENR = 0x12, SATB = 0x13,
};

// The colour of a 4-plane pixel from its two words (planes 0 and 1, planes 2 and 3).
inline uint8_t tilePixel(uint16_t w0, uint16_t w1, int bit) {
    return static_cast<uint8_t>(((w0 >> bit) & 1) | (((w0 >> (bit + 8)) & 1) << 1) | (((w1 >> bit) & 1) << 2) |
                                (((w1 >> (bit + 8)) & 1) << 3));
}

}  // namespace

void HuC6270::reset() {
    st_ = State{};
    // What the BIOS-less boot finds until a game sets them: a 256 by 240 display.
    st_.reg[HDR] = 0x031F;  // HDW 31: 256 pixels
    st_.reg[VPR] = 0x0F02;  // VSW 2, VDS 15
    st_.reg[VDW] = 239;
    st_.reg[VCR] = 4;
}

int HuC6270::increment() const {
    switch ((st_.reg[CR] >> 11) & 3) {
        case 0: return 1;
        case 1: return 32;
        case 2: return 64;
        default: return 128;
    }
}

int HuC6270::displayWidth() const { return std::clamp(((st_.reg[HDR] & 0x7F) + 1) * 8, 8, 512); }

bool HuC6270::irq() const {
    const uint16_t cr = st_.reg[CR], dcr = st_.reg[DCR];
    // CR bits 0-3: collision, overflow, raster, vertical blank; DCR bits 0-1: SATB, VRAM.
    const uint8_t enabled = static_cast<uint8_t>((cr & 1 ? Collision : 0) | (cr & 2 ? Overflow : 0) | (cr & 4 ? Raster : 0) |
                                   (cr & 8 ? VBlank : 0) | (dcr & 1 ? SatbDone : 0) | (dcr & 2 ? DmaDone : 0));
    return (st_.status & enabled) != 0;
}

uint8_t HuC6270::read(uint32_t address) {
    switch (address & 3) {
        case 0: {
            const uint8_t v = st_.status;
            st_.status = 0;
            return v;
        }
        case 2: return st_.ar == VRR ? static_cast<uint8_t>(st_.readBuffer) : 0;
        case 3: {
            if (st_.ar != VRR) return 0;
            const uint8_t v = static_cast<uint8_t>(st_.readBuffer >> 8);
            st_.reg[MARR] = static_cast<uint16_t>(st_.reg[MARR] + increment());
            st_.readBuffer = st_.vram[st_.reg[MARR] & 0x7FFF];
            return v;
        }
        default: return 0;
    }
}

void HuC6270::write(uint32_t address, uint8_t value) {
    switch (address & 3) {
        case 0: st_.ar = value & 0x1F; break;
        case 2: writeRegister(false, value); break;
        case 3: writeRegister(true, value); break;
        default: break;
    }
}

void HuC6270::writeRegister(bool high, uint8_t value) {
    const uint8_t r = st_.ar;
    if (r == VRR) {  // VWR: the word goes to VRAM with its high byte
        if (!high) {
            st_.writeLatch = value;
            return;
        }
        const uint16_t at = st_.reg[MAWR];
        if (at < kVramWords) st_.vram[at] = static_cast<uint16_t>(st_.writeLatch | (value << 8));
        st_.reg[MAWR] = static_cast<uint16_t>(at + increment());
        return;
    }
    if (r > SATB) return;
    uint16_t& reg = st_.reg[r];
    reg = high ? static_cast<uint16_t>((reg & 0x00FF) | (value << 8)) : static_cast<uint16_t>((reg & 0xFF00) | value);
    switch (r) {
        case MARR: st_.readBuffer = st_.vram[reg & 0x7FFF]; break;
        case BYR:
            reg &= 0x1FF;
            st_.yOffset = reg;
            st_.firstDisplayLine = 0;
            break;
        case BXR: reg &= 0x3FF; break;
        case LENR:
            if (high) vramDma();
            break;
        case SATB: st_.satbPending = 1; break;
        default: break;
    }
}

void HuC6270::vramDma() {
    const uint16_t dcr = st_.reg[DCR];
    const int srcStep = (dcr & 0x04) ? -1 : 1, dstStep = (dcr & 0x08) ? -1 : 1;
    uint16_t src = st_.reg[SOUR], dst = st_.reg[DESR];
    for (uint32_t n = 0; n <= st_.reg[LENR]; ++n) {
        if (dst < kVramWords) st_.vram[dst] = st_.vram[src & 0x7FFF];
        src = static_cast<uint16_t>(src + srcStep);
        dst = static_cast<uint16_t>(dst + dstStep);
    }
    st_.reg[SOUR] = src;
    st_.reg[DESR] = dst;
    st_.reg[LENR] = 0xFFFF;
    st_.status |= DmaDone;
}

void HuC6270::satbDma() {
    const uint16_t base = st_.reg[SATB];
    for (int i = 0; i < 256; ++i) st_.sat[i] = st_.vram[(base + i) & 0x7FFF];
    st_.status |= SatbDone;
}

void HuC6270::startFrame() {
    const uint16_t vpr = st_.reg[VPR];
    const int vsw = vpr & 0x1F, vds = vpr >> 8;
    st_.line = 0;
    st_.displayStart = static_cast<int16_t>(vsw + 1 + vds + 2);
    st_.displayEnd = static_cast<int16_t>(st_.displayStart + (st_.reg[VDW] & 0x1FF) + 1);
    st_.inDisplay = 0;
    st_.raster = 0;
    st_.width = static_cast<int16_t>(displayWidth());
}

void HuC6270::startLine() {
    if (st_.line == st_.displayStart) {
        st_.inDisplay = 1;
        st_.raster = 64;
        st_.yOffset = st_.reg[BYR];
        st_.firstDisplayLine = 1;
    }
    if (st_.line == st_.displayEnd && st_.inDisplay) {
        st_.inDisplay = 0;
        if (st_.reg[CR] & 0x08) st_.status |= VBlank;
        if (st_.satbPending || (st_.reg[DCR] & 0x10)) {
            st_.satbPending = 0;
            satbDma();
        }
    }
    if (st_.line >= st_.displayStart && st_.raster == static_cast<int16_t>(st_.reg[RCR] & 0x3FF) &&
        (st_.reg[CR] & 0x04))
        st_.status |= Raster;
}

void HuC6270::spriteLine(int width, uint8_t* color, uint8_t* front, uint8_t* number) {
    std::memset(color, 0, static_cast<size_t>(width));
    const int y = st_.raster;
    bool sprite0 = false;
    uint8_t zeroMask[512] = {};
    int cells = 0;
    for (int n = 0; n < 64; ++n) {
        const uint16_t* s = &st_.sat[n * 4];
        const int sy = s[0] & 0x3FF, attr = s[3];
        const int h = ((attr >> 12) & 3) == 0 ? 16 : ((attr >> 12) & 3) == 1 ? 32 : 64;
        if (y < sy || y >= sy + h) continue;
        const int w = (attr & 0x100) ? 32 : 16;
        cells += w / 16;
        if (cells > 16) {
            if (st_.reg[CR] & 0x02) st_.status |= Overflow;
            break;
        }
        int row = y - sy;
        if (attr & 0x8000) row = h - 1 - row;
        int pattern = (s[2] >> 1) & 0x3FF;
        if (w == 32) pattern &= ~1;
        if (h == 32) pattern &= ~2;
        if (h == 64) pattern &= ~6;
        const int sx = (s[1] & 0x3FF) - 32;
        const bool flipX = (attr & 0x800) != 0;
        const uint8_t pal = static_cast<uint8_t>((attr & 0x0F) << 4);
        const uint8_t pri = (attr & 0x80) ? 1 : 0;
        for (int cx = 0; cx < w / 16; ++cx) {
            const int cell = pattern + (flipX ? (w / 16 - 1 - cx) : cx) + (row >> 4) * 2;
            const int base = (cell * 64 + (row & 15)) & 0x7FFF;
            const uint16_t p0 = st_.vram[base], p1 = st_.vram[(base + 16) & 0x7FFF], p2 = st_.vram[(base + 32) & 0x7FFF],
                           p3 = st_.vram[(base + 48) & 0x7FFF];
            for (int px = 0; px < 16; ++px) {
                const int x = sx + cx * 16 + px;
                if (x < 0 || x >= width) continue;
                const int bit = flipX ? px : 15 - px;
                const uint8_t c = static_cast<uint8_t>(((p0 >> bit) & 1) | (((p1 >> bit) & 1) << 1) |
                                                       (((p2 >> bit) & 1) << 2) | (((p3 >> bit) & 1) << 3));
                if (!c) continue;
                if (n == 0) {
                    zeroMask[x] = 1;
                    sprite0 = true;
                } else if (sprite0 && zeroMask[x] && (st_.reg[CR] & 0x01)) {
                    st_.status |= Collision;
                }
                if (color[x]) continue;  // a lower number is in front
                color[x] = static_cast<uint8_t>(pal | c);
                front[x] = pri;
                number[x] = static_cast<uint8_t>(n);
            }
        }
    }
}

void HuC6270::renderLine(int vceLine, plum::VideoFrame* frame) {
    const bool display = st_.inDisplay != 0;
    if (display && !st_.firstDisplayLine) st_.yOffset = static_cast<uint16_t>((st_.yOffset + 1) & 0x1FF);
    st_.firstDisplayLine = 0;
    const int width = st_.width;
    const uint16_t cr = st_.reg[CR];
    const bool bgOn = display && (cr & 0x80), spritesOn = display && (cr & 0x40);
    // The sprites of every display line, shown or not: their collision and overflow flags.
    uint8_t spColor[512], spFront[512], spNumber[512];
    if (spritesOn) spriteLine(width, spColor, spFront, spNumber);
    else std::memset(spColor, 0, sizeof spColor);

    const int row = vceLine - kFirstLine;
    if (frame && row >= 0 && row < kLines) {
        using plum::Layer;
        using plum::Pixel;
        using plum::Shade;
        plum::VideoFrame& f = *frame;
        if (row == 0) {
            f.width = width;
            f.height = kLines;
            f.aspectLines = kLines;
            f.oneBackground = true;
            f.wideLeft = f.wideRight = 0;
        }
        const uint32_t backdrop = display ? vce_.rgb(0) : vce_.rgb(0x100);
        f.backdrop[static_cast<size_t>(row)] = backdrop;
        const int bxr = st_.reg[BXR] & 0x3FF;
        f.lines[static_cast<size_t>(row)] = {static_cast<int16_t>(-bxr), static_cast<int16_t>(-bxr), display};

        const uint16_t mwr = st_.reg[MWR];
        static constexpr int kMapWidths[4] = {32, 64, 128, 128};
        const int mapW = kMapWidths[(mwr >> 4) & 3], mapH = (mwr & 0x40) ? 64 : 32;
        const int by = st_.yOffset & (mapH * 8 - 1);
        for (int x = 0; x < width; ++x) {
            const size_t i = static_cast<size_t>(row) * plum::VideoFrame::kMaxWidth + static_cast<size_t>(x);
            f.planeA[i] = 0;
            f.planeAInfo[i] = Pixel{};
            uint32_t top = backdrop;
            Pixel topInfo = Pixel{};
            uint8_t bg = 0;
            if (bgOn) {
                const int bx = (bxr + x) & (mapW * 8 - 1);
                const uint16_t bat = st_.vram[((by >> 3) * mapW + (bx >> 3)) & 0x7FFF];
                const uint16_t tile = bat & 0xFFF;
                const uint8_t pal = static_cast<uint8_t>(bat >> 12);
                const int at = (tile * 16 + (by & 7)) & 0x7FFF;
                bg = tilePixel(st_.vram[at], st_.vram[(at + 8) & 0x7FFF], 7 - (bx & 7));
                const Pixel info{static_cast<uint8_t>(pal * 16 + bg), Layer::Back, false, Shade::Normal, tile};
                f.planeBInfo[i] = info;
                if (bg) {
                    f.planeB[i] = vce_.rgb(pal * 16 + bg);
                    top = f.planeB[i];
                    topInfo = info;
                } else {
                    f.planeB[i] = 0;
                }
            } else {
                f.planeB[i] = 0;
                f.planeBInfo[i] = Pixel{};
            }
            if (spColor[x]) {
                const uint32_t c = vce_.rgb(0x100 + spColor[x]);
                f.sprites[i] = c;
                f.spriteInfo[i] = Pixel{spColor[x], Layer::Sprite, spFront[x] != 0, Shade::Normal, spNumber[x]};
                if (!bg || spFront[x]) {
                    top = c;
                    topInfo = f.spriteInfo[i];
                }
            } else {
                f.sprites[i] = 0;
                f.spriteInfo[i] = Pixel{};
            }
            f.rgba[i] = top;
            f.info[i] = topInfo;
        }
    }

    ++st_.line;
    if (st_.inDisplay || st_.line > st_.displayStart) ++st_.raster;
}

}  // namespace plumpce
