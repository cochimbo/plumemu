// The VIP's memory, registers, worlds and frames.
#include "vip.h"

#include <algorithm>
#include <cstring>

namespace plumvb {

namespace {

// When things happen in a display frame (cycles of 20 MHz): the left eye's buffer is shown
// between 3 and 8 ms, the right one's between 13 and 18 ms; the drawing of a game frame
// starts with it and takes 28 rows of 8 lines.
constexpr int kLeftStart = 60000, kLeftEnd = 160000, kRightStart = 260000, kRightEnd = 360000;
constexpr int kFclkEnd = 200000;
constexpr int kRows = 28;
constexpr int kRowCycles = 3600;

inline int sext(uint32_t v, int bits) {
    const uint32_t m = 1u << (bits - 1);
    v &= (1u << bits) - 1;
    return static_cast<int>((v ^ m) - m);
}

// The shades drawn this row, both eyes: -1 none yet (the backdrop).
struct RowBuffer {
    int8_t dot[2][8][Vip::kWidth];
};
thread_local RowBuffer row;
thread_local int rowY0 = 0;

}  // namespace

void Vip::reset() {
    std::fill(vram_.begin(), vram_.end(), uint8_t{0});
    pending_ = enable_ = 0;
    dpctrl_ = xpctrl_ = 0;
    std::memset(brt_, 0, sizeof brt_);
    rest_ = 0;
    frmcyc_ = 0;
    std::memset(spt_, 0, sizeof spt_);
    std::memset(gplt_, 0, sizeof gplt_);
    std::memset(jplt_, 0, sizeof jplt_);
    bkcol_ = 0;
    cycle_ = 0;
    frameCount_ = 0;
    drawBuf_ = 0;
    drawing_ = false;
    drawRow_ = 0;
    displaying_ = -1;
    xpEnable_ = false;
    overtime_ = false;
    startFrame();
    pending_ = 0;
}

uint32_t Vip::charAddress(uint32_t a) const {
    // 0x78000-0x7FFFF: the four tables of 512 characters, one after the other.
    const uint32_t off = a - 0x78000;
    return 0x6000 + (off >> 13) * 0x8000 + (off & 0x1FFF);
}

uint16_t Vip::read16(uint32_t a) {
    a &= 0x7FFFE;
    if (a < kVramSize) return vram16(a);
    if (a >= 0x78000) return vram16(charAddress(a));
    if ((a & 0x7FF80) == 0x5F800) return reg(a & 0x7E);
    return 0;
}

uint8_t Vip::read8(uint32_t a) {
    const uint16_t v = read16(a);
    return static_cast<uint8_t>((a & 1) ? v >> 8 : v);
}

void Vip::write16(uint32_t a, uint16_t value) {
    a &= 0x7FFFE;
    uint32_t at = a;
    if (a >= 0x78000) at = charAddress(a);
    else if (a >= kVramSize) {
        if ((a & 0x7FF80) == 0x5F800) writeReg(a & 0x7E, value);
        return;
    }
    vram_[at] = static_cast<uint8_t>(value);
    vram_[at + 1] = static_cast<uint8_t>(value >> 8);
}

void Vip::write8(uint32_t a, uint8_t value) {
    a &= 0x7FFFF;
    if (a < kVramSize) {
        vram_[a] = value;
        return;
    }
    if (a >= 0x78000) {
        vram_[charAddress(a & ~1u) + (a & 1)] = value;
        return;
    }
    if ((a & 0x7FF80) == 0x5F800) writeReg(a & 0x7E, value);  // the registers take halfwords
}

uint16_t Vip::reg(uint32_t offset) const {
    switch (offset) {
    case 0x00: return pending_;
    case 0x02: return enable_;
    case 0x20: {  // DPSTTS
        uint16_t v = static_cast<uint16_t>((dpctrl_ & 0x0702) | 0x40);
        if (displaying_ >= 0 && (dpctrl_ & 2)) {
            const int shown = drawBuf_ ^ 1;
            v |= static_cast<uint16_t>(displaying_ == 0 ? (shown ? 0x10 : 0x04) : (shown ? 0x20 : 0x08));
        }
        if (cycle_ < kFclkEnd) v |= 0x80;
        return v;
    }
    case 0x24: return brt_[0];
    case 0x26: return brt_[1];
    case 0x28: return brt_[2];
    case 0x2A: return rest_;
    case 0x2E: return frmcyc_;
    case 0x30: return 0;  // CTA: the column table is not read here
    case 0x40: {          // XPSTTS
        uint16_t v = static_cast<uint16_t>(xpctrl_ & 2);
        if (drawing_) v |= static_cast<uint16_t>((drawBuf_ ? 0x08 : 0x04) | 0x8000);
        if (overtime_) v |= 0x10;
        v |= static_cast<uint16_t>(std::min(drawRow_, kRows - 1) << 8);
        return v;
    }
    case 0x44: return 2;  // VER
    case 0x48: case 0x4A: case 0x4C: case 0x4E: return spt_[(offset - 0x48) / 2];
    case 0x60: case 0x62: case 0x64: case 0x66: return gplt_[(offset - 0x60) / 2];
    case 0x68: case 0x6A: case 0x6C: case 0x6E: return jplt_[(offset - 0x68) / 2];
    case 0x70: return bkcol_;
    default: return 0;
    }
}

void Vip::writeReg(uint32_t offset, uint16_t v) {
    switch (offset) {
    case 0x02: enable_ = v & 0xE01F; break;
    case 0x04: pending_ &= static_cast<uint16_t>(~v); break;
    case 0x22:  // DPCTRL
        if (v & 1) pending_ &= static_cast<uint16_t>(~(kScanErr | kLfbEnd | kRfbEnd | kGameStart | kFrameStart | kTimeErr));
        dpctrl_ = v & 0x0702;
        break;
    case 0x24: brt_[0] = static_cast<uint8_t>(v); break;
    case 0x26: brt_[1] = static_cast<uint8_t>(v); break;
    case 0x28: brt_[2] = static_cast<uint8_t>(v); break;
    case 0x2A: rest_ = v & 0xFF; break;
    case 0x2E: frmcyc_ = v & 15; break;
    case 0x42:  // XPCTRL
        if (v & 1) {
            pending_ &= static_cast<uint16_t>(~(kXpEnd | kSbHit | kTimeErr));
            drawing_ = false;
            overtime_ = false;
        }
        xpctrl_ = v & 0x1F02;
        break;
    case 0x48: case 0x4A: case 0x4C: case 0x4E: spt_[(offset - 0x48) / 2] = v & 0x3FF; break;
    case 0x60: case 0x62: case 0x64: case 0x66: gplt_[(offset - 0x60) / 2] = static_cast<uint8_t>(v & 0xFC); break;
    case 0x68: case 0x6A: case 0x6C: case 0x6E: jplt_[(offset - 0x68) / 2] = static_cast<uint8_t>(v & 0xFC); break;
    case 0x70: bkcol_ = v & 3; break;
    default: break;
    }
}

void Vip::startFrame() {
    pending_ |= kFrameStart;
    if (frameCount_ == 0) {
        pending_ |= kGameStart;
        drawBuf_ ^= 1;
        xpEnable_ = (xpctrl_ & 2) != 0;
        if (xpEnable_) {
            if (drawing_) {  // the last one did not end in time
                overtime_ = true;
                pending_ |= kTimeErr;
            }
            drawing_ = true;
            drawRow_ = 0;
        }
    }
    frameCount_ = (frameCount_ + 1) % (frmcyc_ + 1);
}

int Vip::cyclesToEvent(int limit) const {
    int next = kFrameCycles;
    if (drawing_) next = std::min(next, (drawRow_ + 1) * kRowCycles);
    for (int t : {kLeftStart, kLeftEnd, kRightStart, kRightEnd})
        if (t > cycle_) next = std::min(next, t);
    return std::max(1, std::min(limit, next - cycle_));
}

void Vip::run(int cycles) {
    const int from = cycle_, to = cycle_ + cycles;
    cycle_ = to;
    while (drawing_ && (drawRow_ + 1) * kRowCycles <= to) {
        drawRow(drawRow_);
        if (drawRow_ == ((xpctrl_ >> 8) & 0x1F)) pending_ |= kSbHit;
        if (++drawRow_ == kRows) {
            drawing_ = false;
            pending_ |= kXpEnd;
        }
    }
    auto crossed = [&](int t) { return from < t && t <= to; };
    if (crossed(kLeftStart)) displaying_ = 0;
    if (crossed(kLeftEnd)) {
        displaying_ = -1;
        pending_ |= kLfbEnd;
    }
    if (crossed(kRightStart)) displaying_ = 1;
    if (crossed(kRightEnd)) {
        displaying_ = -1;
        pending_ |= kRfbEnd;
    }
}

bool Vip::frameDone() const { return cycle_ >= kFrameCycles; }

void Vip::newFrame() {
    cycle_ -= kFrameCycles;
    startFrame();
}

void Vip::drawAll() {
    for (int r = 0; r < kRows; ++r) drawRow(r);
}

int Vip::charDot(uint16_t cell, int cx, int cy) const {
    const uint32_t c = cell & 0x7FF;
    if (cell & 0x2000) cx = 7 - cx;
    if (cell & 0x1000) cy = 7 - cy;
    const uint16_t bits = vram16(0x6000 + (c >> 9) * 0x8000 + (c & 511) * 16 + static_cast<uint32_t>(cy) * 2);
    return (bits >> (cx * 2)) & 3;
}

int Vip::bgDot(int px, int py, int scx, int scy, bool over, int mapBase, uint16_t overCell) const {
    const int w = 512 << scx, h = 512 << scy;
    uint16_t cell;
    if (over && (px < 0 || py < 0 || px >= w || py >= h)) {
        cell = overCell;
    } else {
        px &= w - 1;
        py &= h - 1;
        const int map = (mapBase + (py >> 9) * (1 << scx) + (px >> 9)) & 15;
        cell = vram16(0x20000u + static_cast<uint32_t>(map) * 0x2000u +
                      static_cast<uint32_t>(((py >> 3) & 63) * 64 + ((px >> 3) & 63)) * 2u);
    }
    const int v = charDot(cell, px & 7, py & 7);
    if (!v) return -1;
    return (gplt_[cell >> 14] >> (v * 2)) & 3;
}

void Vip::put(int eye, int x, int y, int shade) {
    if (x < 0 || x >= kWidth || shade < 0) return;
    row.dot[eye][y - rowY0][x] = static_cast<int8_t>(shade);
}

void Vip::bgWorld(const uint16_t* h, int y0, int y1) {
    const int mode = (h[0] >> 12) & 3;
    const bool on[2] = {(h[0] & 0x8000) != 0, (h[0] & 0x4000) != 0};
    const int scx = (h[0] >> 10) & 3, scy = (h[0] >> 8) & 3;
    const bool over = (h[0] & 0x80) != 0;
    const int mapBase = h[0] & 15;
    const int gx = sext(h[1], 10), gp = sext(h[2], 10), gy = static_cast<int16_t>(h[3]);
    const int mx = sext(h[4], 13), mp = sext(h[5], 15), my = sext(h[6], 13);
    const int width = (h[7] & 0x1FFF) + 1, height = h[8] + 1;
    const uint32_t params = 0x20000u + static_cast<uint32_t>(h[9]) * 2u;
    const uint16_t overCell = vram16(0x20000u + static_cast<uint32_t>(h[10]) * 2u);
    for (int y = std::max(y0, gy); y < y1 && y < gy + height; ++y) {
        const int j = y - gy;
        for (int eye = 0; eye < 2; ++eye) {
            if (!on[eye]) continue;
            const int sx0 = gx + (eye ? gp : -gp);
            const int first = std::max(0, -sx0), last = std::min(width, kWidth - sx0);
            if (mode == 2) {  // affine: each line its own origin and steps, in fixed point
                const uint32_t p = params + static_cast<uint32_t>(j) * 16u;
                const int amx = static_cast<int16_t>(vram16(p)), amp = static_cast<int16_t>(vram16(p + 2));
                const int amy = static_cast<int16_t>(vram16(p + 4));
                const int adx = static_cast<int16_t>(vram16(p + 6)), ady = static_cast<int16_t>(vram16(p + 8));
                const int off = eye == 0 ? (amp < 0 ? -amp : 0) : (amp > 0 ? amp : 0);
                for (int i = first; i < last; ++i) {
                    const int k = i + off;
                    const int px = (amx * 64 + adx * k) >> 9, py = (amy * 64 + ady * k) >> 9;
                    put(eye, sx0 + i, y, bgDot(px, py, scx, scy, over, mapBase, overCell));
                }
                continue;
            }
            int sx = mx + (eye ? mp : -mp);
            if (mode == 1) sx += sext(vram16(params + static_cast<uint32_t>(j) * 4u + static_cast<uint32_t>(eye) * 2u), 13);
            const int py = my + j;
            for (int i = first; i < last; ++i) put(eye, sx0 + i, y, bgDot(sx + i, py, scx, scy, over, mapBase, overCell));
        }
    }
}

void Vip::objWorld(int group, int y0, int y1) {
    const int end = spt_[group] & 1023;
    const int start = group > 0 ? (spt_[group - 1] + 1) & 1023 : 0;
    const int count = ((end - start) & 1023) + 1;
    for (int n = 0; n < count; ++n) {
        const int o = (end - n) & 1023;  // from the last one down: the lower ones end on top
        const uint32_t a = 0x3E000u + static_cast<uint32_t>(o) * 8u;
        const uint16_t h1 = vram16(a + 2), h3 = vram16(a + 6);
        const bool on[2] = {(h1 & 0x8000) != 0, (h1 & 0x4000) != 0};
        if (!on[0] && !on[1]) continue;
        const int jx = sext(vram16(a), 10), jp = sext(h1, 10);
        int jy = vram16(a + 4) & 0xFF;
        if (jy > 224) jy -= 256;
        for (int y = std::max(y0, jy); y < y1 && y < jy + 8; ++y) {
            for (int eye = 0; eye < 2; ++eye) {
                if (!on[eye]) continue;
                const int x0 = jx + (eye ? jp : -jp);
                for (int cx = 0; cx < 8; ++cx) {
                    const int v = charDot(h3, cx, y - jy);
                    if (v) put(eye, x0 + cx, y, (jplt_[h3 >> 14] >> (v * 2)) & 3);
                }
            }
        }
    }
}

void Vip::drawRow(int r) {
    const int y0 = r * 8, y1 = y0 + 8;
    rowY0 = y0;
    std::memset(row.dot, static_cast<int8_t>(bkcol_), sizeof row.dot);
    int group = 3;
    for (int w = 31; w >= 0; --w) {
        uint16_t h[16];
        for (int i = 0; i < 16; ++i) h[i] = vram16(0x3D800u + static_cast<uint32_t>(w) * 32u + static_cast<uint32_t>(i) * 2u);
        if (h[0] & 0x40) break;  // END
        if (((h[0] >> 12) & 3) == 3) {
            if (h[0] & 0xC000) objWorld(group, y0, y1);
            group = (group - 1) & 3;
            continue;
        }
        if (!(h[0] & 0xC000)) continue;
        bgWorld(h, y0, y1);
    }
    // Into the frame buffers being drawn: by columns, 4 dots a byte, the top one lowest.
    for (int eye = 0; eye < 2; ++eye) {
        const uint32_t base = bufferBase(eye, drawBuf_);
        for (int x = 0; x < kWidth; ++x) {
            uint16_t bits = 0;
            for (int i = 0; i < 8; ++i) bits |= static_cast<uint16_t>((row.dot[eye][i][x] & 3) << (i * 2));
            const uint32_t at = base + static_cast<uint32_t>(x) * 64u + static_cast<uint32_t>(y0 / 4);
            vram_[at] = static_cast<uint8_t>(bits);
            vram_[at + 1] = static_cast<uint8_t>(bits >> 8);
        }
    }
}

int Vip::shownDot(int eye, int x, int y) const {
    const uint32_t at = bufferBase(eye, drawBuf_ ^ 1) + static_cast<uint32_t>(x) * 64u + static_cast<uint32_t>(y / 4);
    return (vram_[at] >> ((y & 3) * 2)) & 3;
}

void Vip::output(plum::VideoFrame& f, Stereo stereo) const {
    using plum::VideoFrame;
    f.width = kWidth;
    f.height = kHeight;
    f.aspectLines = kHeight;
    f.screenAspect = static_cast<float>(kWidth) / kHeight;
    f.oneBackground = true;
    f.interlaced = false;
    f.wideLeft = f.wideRight = 0;
    // Each shade's light: 0 dark, then the brightness registers (the third the sum of all).
    int level[4] = {0, brt_[0], brt_[1], brt_[0] + brt_[1] + brt_[2]};
    for (int& l : level) l = std::min(255, l * 2);
    const bool on = (dpctrl_ & 2) != 0;
    for (int y = 0; y < kHeight; ++y) {
        f.backdrop[static_cast<size_t>(y)] = 0xFF000000u;
        f.lines[static_cast<size_t>(y)] = {0, 0, on};
        for (int x = 0; x < kWidth; ++x) {
            const size_t i = static_cast<size_t>(y) * VideoFrame::kMaxWidth + static_cast<size_t>(x);
            const int l = on ? shownDot(0, x, y) : 0, r = on ? shownDot(1, x, y) : 0;
            uint32_t c;
            int shade;
            switch (stereo) {
            case Stereo::LeftEye: c = 0xFF000000u | static_cast<uint32_t>(level[l]) << 16, shade = l; break;
            case Stereo::RightEye: c = 0xFF000000u | static_cast<uint32_t>(level[r]) << 16, shade = r; break;
            default: {
                const uint32_t cr = static_cast<uint32_t>(level[l]), cc = static_cast<uint32_t>(level[r]);
                c = 0xFF000000u | cr << 16 | cc << 8 | cc;
                shade = std::max(l, r);
                break;
            }
            }
            const plum::Pixel p{static_cast<uint8_t>(shade), plum::Layer::Back, false, plum::Shade::Normal, 0};
            f.rgba[i] = c;
            f.info[i] = p;
            f.planeB[i] = shade ? c : 0;
            f.planeBInfo[i] = shade ? p : plum::Pixel{};
            f.planeA[i] = 0;
            f.planeAInfo[i] = plum::Pixel{};
            f.sprites[i] = 0;
            f.spriteInfo[i] = plum::Pixel{};
        }
    }
}

}  // namespace plumvb
