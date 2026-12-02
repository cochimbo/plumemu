// The V9938 (and the TMS9918A it can be): ports, lines and commands.
#include "v9938.h"

#include <cstring>

namespace plummsx {

namespace {
// The TMS9918A's colours.
constexpr uint32_t kTms[16] = {0xFF000000, 0xFF000000, 0xFF21C842, 0xFF5EDC78, 0xFF5455ED, 0xFF7D76FC,
                               0xFFD4524D, 0xFF42EBF5, 0xFFFC5554, 0xFFFF7978, 0xFFD4C154, 0xFFE6CE80,
                               0xFF21B03B, 0xFFC95BBA, 0xFFCCCCCC, 0xFFFFFFFF};
// The V9938's palette as it starts (and as the MSX2's BIOS sets it), 0x0RGB of 3 bits each.
constexpr uint16_t kDefaultPalette[16] = {0x000, 0x000, 0x161, 0x373, 0x117, 0x237, 0x511, 0x267,
                                          0x711, 0x733, 0x661, 0x664, 0x141, 0x625, 0x555, 0x777};
// Graphic 7's sprites have colours of their own (GGGRRRBB).
constexpr uint8_t kG7Sprite[16] = {0x00, 0x02, 0x10, 0x12, 0x80, 0x82, 0x90, 0x92,
                                   0x49, 0x0B, 0x59, 0x4B, 0xD1, 0xD3, 0xDA, 0xDB};

uint32_t rgb3(int r, int g, int b) {
    return 0xFF000000u | static_cast<uint32_t>(r * 255 / 7) << 16 | static_cast<uint32_t>(g * 255 / 7) << 8 |
           static_cast<uint32_t>(b * 255 / 7);
}
uint32_t g7(uint8_t c) { return rgb3((c >> 2) & 7, c >> 5, (c & 3) * 7 / 3); }
}  // namespace

void V9938::reset() {
    std::memset(regs_, 0, sizeof regs_);
    std::memset(status_, 0, sizeof status_);
    addr_ = 0;
    latch_ = 0;
    second_ = false;
    buffer_ = 0;
    palLatch_ = 0;
    palSecond_ = false;
    for (int i = 0; i < 16; ++i) paletteRaw_[i] = kDefaultPalette[i];
    cachePalette();
    lineIrq_ = frameIrq_ = false;
    line_ = 0;
    hr_ = false;
    cmd_ = Command{};
}

void V9938::cachePalette() {
    for (int i = 0; i < 16; ++i) {
        const uint16_t v = paletteRaw_[i];
        palette_[i] = rgb3((v >> 8) & 7, (v >> 4) & 7, v & 7);
    }
}

V9938::Mode V9938::mode() const {
    const bool m1 = regs_[1] & 0x10, m2 = regs_[1] & 0x08, m3 = regs_[0] & 0x02;
    const bool m4 = !tms_ && (regs_[0] & 0x04), m5 = !tms_ && (regs_[0] & 0x08);
    if (m1) return m3 && !tms_ ? Mode::Text2 : Mode::Text1;
    if (m2) return Mode::Multicolor;
    if (m5) return m4 && m3 ? Mode::Graphic7 : m3 ? Mode::Graphic6 : Mode::Graphic5;
    if (m4) return m3 ? Mode::Graphic4 : Mode::Graphic3;
    return m3 ? Mode::Graphic2 : Mode::Graphic1;
}

bool V9938::bitmap() const {
    const Mode m = mode();
    return m == Mode::Graphic4 || m == Mode::Graphic5 || m == Mode::Graphic6 || m == Mode::Graphic7;
}

bool V9938::irq() const { return (frameIrq_ && (regs_[1] & 0x20)) || (!tms_ && lineIrq_ && (regs_[0] & 0x10)); }

// The ports.

uint8_t V9938::readData() {
    second_ = false;
    const uint8_t v = buffer_;
    const uint32_t mask = tms_ ? 0x3FFF : 0x1FFFF;
    buffer_ = vram_[addr_ & mask];
    addr_ = (addr_ + 1) & mask;
    if (!tms_) regs_[14] = static_cast<uint8_t>(addr_ >> 14);
    return v;
}

void V9938::writeData(uint8_t value) {
    second_ = false;
    const uint32_t mask = tms_ ? 0x3FFF : 0x1FFFF;
    vram_[addr_ & mask] = value;
    buffer_ = value;
    addr_ = (addr_ + 1) & mask;
    if (!tms_) regs_[14] = static_cast<uint8_t>(addr_ >> 14);
}

uint8_t V9938::readStatus() {
    second_ = false;
    const int which = tms_ ? 0 : regs_[15] & 15;
    switch (which) {
    case 0: {
        const uint8_t s = static_cast<uint8_t>((frameIrq_ ? 0x80 : 0) | (status_[0] & 0x7F));
        frameIrq_ = false;
        status_[0] &= 0x1F;
        return s;
    }
    case 1: {
        const uint8_t s = static_cast<uint8_t>(lineIrq_ ? 1 : 0);  // ID 0: a V9938
        lineIrq_ = false;
        return s;
    }
    case 2: {
        hr_ = !hr_;
        const bool vr = line_ >= height();
        return static_cast<uint8_t>(0x80 | (vr ? 0x40 : 0) | (hr_ ? 0x20 : 0) | (status_[2] & 0x10) | 0x0C |
                                    (cmd_.active ? 0x01 : 0));
    }
    case 7: {
        const uint8_t v = status_[7];
        if (cmd_.active && cmd_.op == 10) status_[7] = commandRead();
        return v;
    }
    case 8: return status_[8];
    case 9: return static_cast<uint8_t>(0xFE | (status_[9] & 1));
    default: return status_[which];
    }
}

void V9938::writeControl(uint8_t value) {
    if (!second_) {
        latch_ = value;
        second_ = true;
        if (tms_) addr_ = (addr_ & 0x3F00) | value;
        return;
    }
    second_ = false;
    if (value & 0x80) {
        setRegister(tms_ ? value & 7 : value & 0x3F, latch_);
        return;
    }
    addr_ = static_cast<uint32_t>((tms_ ? 0 : (regs_[14] & 7) << 14) | (value & 0x3F) << 8 | latch_);
    if (!(value & 0x40)) {
        const uint32_t mask = tms_ ? 0x3FFF : 0x1FFFF;
        buffer_ = vram_[addr_];
        addr_ = (addr_ + 1) & mask;
        if (!tms_) regs_[14] = static_cast<uint8_t>(addr_ >> 14);
    }
}

void V9938::writePalette(uint8_t value) {
    if (tms_) return;
    if (!palSecond_) {
        palLatch_ = value;
        palSecond_ = true;
        return;
    }
    palSecond_ = false;
    const int i = regs_[16] & 15;
    paletteRaw_[i] = static_cast<uint16_t>(((palLatch_ >> 4) & 7) << 8 | (value & 7) << 4 | (palLatch_ & 7));
    cachePalette();
    regs_[16] = static_cast<uint8_t>((i + 1) & 15);
}

void V9938::writeIndirect(uint8_t value) {
    if (tms_) return;
    const int r = regs_[17] & 0x3F;
    if (r != 17) setRegister(r, value);
    if (!(regs_[17] & 0x80)) regs_[17] = static_cast<uint8_t>((regs_[17] & 0xC0) | ((r + 1) & 0x3F));
}

void V9938::setRegister(int r, uint8_t value) {
    if (r >= 47) return;
    if (r == 16) palSecond_ = false;
    if (r == 44 && cmd_.active) {
        regs_[44] = value;
        commandData(value);
        return;
    }
    regs_[r] = value;
    if (r == 46) command(value);
}

// The lines.

void V9938::runLine(int line, bool draw, plum::VideoFrame& f) {
    line_ = line;
    const int h = height();
    if (!tms_ && line < h && line == ((regs_[19] - regs_[23]) & 0xFF)) lineIrq_ = true;
    if (line < h) {
        if (draw || (regs_[1] & 0x40)) renderLine(line, f);
        if (!draw) return;
    } else if (line == h) {
        frameIrq_ = true;
    }
}

void V9938::spritesMode1(int y, uint8_t* color, uint8_t* number) {
    bool taken[256] = {};
    const uint32_t attr = tms_ ? (regs_[5] & 0x7F) << 7 : ((regs_[11] & 3) << 15 | regs_[5] << 7);
    const uint32_t patterns = tms_ ? (regs_[6] & 7) << 11 : (regs_[6] & 0x3F) << 11;
    const int size = (regs_[1] & 2) ? 16 : 8, mag = regs_[1] & 1, height = size << mag;
    int count = 0, last = 0;
    for (int s = 0; s < 32; ++s) {
        last = s;
        const uint8_t* a = &vram_[(attr + static_cast<uint32_t>(s) * 4) & 0x1FFFF];
        if (a[0] == 208) break;
        const int top = (a[0] > 0xE0 ? a[0] - 256 : a[0]) + 1;
        const int d = ((y - top) & 0xFF);
        if (d >= height) continue;
        if (++count > 4) {
            if (!(status_[0] & 0x40)) status_[0] = static_cast<uint8_t>((status_[0] & 0xA0) | 0x40 | s);
            if (!unlimitedSprites_) break;
        }
        const int x0 = (a[3] & 0x80) ? a[1] - 32 : a[1];
        const int c = a[3] & 15;
        const int name = size == 16 ? (a[2] & 0xFC) : a[2];
        const uint32_t base = patterns + static_cast<uint32_t>(name) * 8 + static_cast<uint32_t>(d >> mag);
        for (int px = 0; px < height; ++px) {
            const int col = px >> mag;
            const uint8_t bits = vram_[(base + (col >= 8 ? 16 : 0)) & 0x1FFFF];
            if (!((bits << (col & 7)) & 0x80)) continue;
            const int x = x0 + px;
            if (x < 0 || x >= 256) continue;
            if (taken[x]) {
                if (count <= 4) status_[0] |= 0x20;
                continue;
            }
            taken[x] = true;
            if (c) {
                color[x] = static_cast<uint8_t>(c + 1);
                number[x] = static_cast<uint8_t>(s);
            }
        }
    }
    if (!(status_[0] & 0x40)) status_[0] = static_cast<uint8_t>((status_[0] & 0xE0) | last);
}

void V9938::spritesMode2(int y, uint8_t* color, uint8_t* number) {
    bool taken[256] = {};
    const uint32_t base = ((regs_[11] & 3) << 15 | regs_[5] << 7) & 0x1FC00;
    const uint32_t attr = base | 0x200, colors = base;
    const uint32_t patterns = (regs_[6] & 0x3F) << 11;
    const int size = (regs_[1] & 2) ? 16 : 8, mag = regs_[1] & 1, height = size << mag;
    const bool tp = regs_[8] & 0x20;  // colour 0 is a colour, not a hole
    // The line's sprites first (8 of them, unless unlimited), then each dot from them.
    struct Line {
        int x0, s;
        uint8_t lc;
        uint16_t bits;  // the 16 (or 8) dots, the leftmost in bit 15
    };
    Line on[32];
    int n = 0, count = 0, last = 0;
    bool anyPlain = false;  // a sprite without CC on the line, which those with it join
    for (int s = 0; s < 32; ++s) {
        last = s;
        const uint8_t* a = &vram_[(attr + static_cast<uint32_t>(s) * 4) & 0x1FFFF];
        if (a[0] == 216) break;
        const int d = (y - a[0] - 1) & 0xFF;
        if (d >= height) continue;
        if (++count > 8) {
            if (!(status_[0] & 0x40)) status_[0] = static_cast<uint8_t>((status_[0] & 0xA0) | 0x40 | s);
            if (!unlimitedSprites_) break;
        }
        const uint8_t lc = vram_[(colors + static_cast<uint32_t>(s) * 16 + static_cast<uint32_t>(d >> mag)) & 0x1FFFF];
        const bool cc = lc & 0x40;
        // A sprite with CC before any without it on the line is not shown.
        if (cc && !anyPlain) continue;
        if (!cc) anyPlain = true;
        const int name = size == 16 ? (a[2] & 0xFC) : a[2];
        const uint32_t pat = patterns + static_cast<uint32_t>(name) * 8 + static_cast<uint32_t>(d >> mag);
        const uint16_t bits = static_cast<uint16_t>(vram_[pat & 0x1FFFF] << 8 |
                                                    (size == 16 ? vram_[(pat + 16) & 0x1FFFF] : 0));
        on[n++] = Line{(lc & 0x80) ? a[1] - 32 : a[1], s, lc, bits};
        // The collision: two sprites without CC (nor IC) on the same dot.
        if (cc || (lc & 0x20) || count > 8) continue;
        for (int px = 0; px < height; ++px) {
            if (!((bits << (px >> mag)) & 0x8000)) continue;
            const int x = on[n - 1].x0 + px;
            if (x < 0 || x >= 256) continue;
            if (taken[x]) status_[0] |= 0x20;
            taken[x] = true;
        }
    }
    const auto dot = [&](const Line& l, int x) {
        const int px = x - l.x0;
        return px >= 0 && px < height && ((l.bits << (px >> mag)) & 0x8000);
    };
    for (int x = 0; x < 256; ++x) {
        // The first sprite with a dot here shows it, its colour ORed with those of the sprites
        // with CC right after it that have a dot here too (how a sprite gets 3 or more colours).
        for (int i = 0; i < n; ++i) {
            if (!dot(on[i], x)) continue;
            int c = on[i].lc & 15;
            if (!c && !tp) continue;
            for (int j = i + 1; j < n && (on[j].lc & 0x40); ++j)
                if (dot(on[j], x)) c |= on[j].lc & 15;
            color[x] = static_cast<uint8_t>(c + 1);
            number[x] = static_cast<uint8_t>(on[i].s);
            break;
        }
    }
    if (!(status_[0] & 0x40)) status_[0] = static_cast<uint8_t>((status_[0] & 0xE0) | last);
}

void V9938::renderLine(int y, plum::VideoFrame& f) {
    using plum::Layer;
    using plum::Pixel;
    using plum::Shade;
    using plum::VideoFrame;
    const Mode m = mode();
    const bool wide = m == Mode::Text2 || m == Mode::Graphic5 || m == Mode::Graphic6;
    const int h = height();
    if (y == 0) {
        f.width = wide ? 512 : 256;
        f.height = h;
        f.aspectLines = h;
        f.screenAspect = 0;
        f.oneBackground = true;
        f.interlaced = false;
        f.wideLeft = f.wideRight = 0;
    }
    if (y >= f.height) return;
    const auto pal = [&](int i) { return tms_ ? kTms[i & 15] : palette_[i & 15]; };
    const uint32_t backdrop = m == Mode::Graphic7 ? g7(regs_[7]) : pal(regs_[7] & 15);
    f.backdrop[static_cast<size_t>(y)] = backdrop;
    const bool on = (regs_[1] & 0x40) != 0;
    f.lines[static_cast<size_t>(y)] = {0, 0, on};

    // The background at 512 dots (a 256-dot mode's each twice): its colour, whether it is
    // there (not transparent) and its tile.
    static uint32_t bg[512];
    static bool solid[512];
    static uint16_t src[512];
    static uint8_t idx[512];
    std::memset(solid, 0, sizeof solid);
    std::memset(src, 0, sizeof src);
    std::memset(idx, 0, sizeof idx);
    uint8_t spr[256] = {}, sprNum[256] = {};
    const int vy = tms_ ? y : (y + regs_[23]) & 0xFF;
    const auto put256 = [&](int x, int colorIndex, uint16_t tile) {
        if (!colorIndex) return;
        bg[x * 2] = bg[x * 2 + 1] = pal(colorIndex);
        solid[x * 2] = solid[x * 2 + 1] = true;
        src[x * 2] = src[x * 2 + 1] = tile;
        idx[x * 2] = idx[x * 2 + 1] = static_cast<uint8_t>(colorIndex);
    };
    if (on) {
        const uint32_t names = tms_ ? (regs_[2] & 0x0F) << 10 : (regs_[2] & 0x7F) << 10;
        const uint32_t patterns = tms_ ? (regs_[4] & 7) << 11 : (regs_[4] & 0x3F) << 11;
        switch (m) {
        case Mode::Text1:
        case Mode::Text2: {
            const bool t2 = m == Mode::Text2;
            const int cols = t2 ? 80 : 40;
            const uint32_t nt = t2 ? (names & 0x1F000) : names;
            const int fg = regs_[7] >> 4, bgc = regs_[7] & 15;
            for (int c = 0; c < cols; ++c) {
                const int name = vram_[(nt + static_cast<uint32_t>((vy >> 3) * cols + c)) & 0x1FFFF];
                const uint8_t bits = vram_[(patterns + static_cast<uint32_t>(name) * 8 + (vy & 7)) & 0x1FFFF];
                for (int p = 0; p < 6; ++p) {
                    const int ci = (bits << p) & 0x80 ? fg : bgc;
                    if (t2) {
                        const int x = 16 + c * 6 + p;
                        if (ci) bg[x] = pal(ci), solid[x] = true, src[x] = static_cast<uint16_t>(name), idx[x] = static_cast<uint8_t>(ci);
                    } else {
                        put256(8 + c * 6 + p, ci, static_cast<uint16_t>(name));
                    }
                }
            }
            break;
        }
        case Mode::Graphic1:
        case Mode::Graphic2:
        case Mode::Graphic3:
        case Mode::Multicolor: {
            const uint32_t colorBase = tms_ ? regs_[3] << 6 : ((regs_[10] & 7) << 14 | regs_[3] << 6);
            for (int c = 0; c < 32; ++c) {
                const int name = vram_[(names + static_cast<uint32_t>((vy >> 3) * 32 + c)) & 0x1FFFF];
                uint8_t bits, colors;
                int number = name;
                if (m == Mode::Multicolor) {
                    bits = 0xF0;
                    colors = vram_[(patterns + static_cast<uint32_t>(name) * 8 + ((vy >> 5) & 3) * 2 + ((vy >> 2) & 1)) & 0x1FFFF];
                } else if (m == Mode::Graphic1) {
                    bits = vram_[(patterns + static_cast<uint32_t>(name) * 8 + (vy & 7)) & 0x1FFFF];
                    colors = vram_[(colorBase + static_cast<uint32_t>(name >> 3)) & 0x1FFFF];
                } else {
                    number = name | (vy >> 6) << 8;
                    const uint32_t pg = (tms_ ? (regs_[4] & 4) << 11 : (regs_[4] & 0x3C) << 11) +
                                        (static_cast<uint32_t>(number & ((regs_[4] & 3) << 8 | 0xFF)) << 3) + (vy & 7);
                    const uint32_t ct = (tms_ ? (regs_[3] & 0x80) << 6 : ((regs_[10] & 7) << 14 | (regs_[3] & 0x80) << 6)) +
                                        (static_cast<uint32_t>(number & ((regs_[3] & 0x7F) << 3 | 7)) << 3) + (vy & 7);
                    bits = vram_[pg & 0x1FFFF];
                    colors = vram_[ct & 0x1FFFF];
                }
                for (int p = 0; p < 8; ++p) put256(c * 8 + p, (bits << p) & 0x80 ? colors >> 4 : colors & 15, static_cast<uint16_t>(number));
            }
            break;
        }
        case Mode::Graphic4: {
            const uint32_t row = ((regs_[2] & 0x60) << 10) | static_cast<uint32_t>(vy) << 7;
            for (int x = 0; x < 256; ++x) {
                const uint8_t b = vram_[(row | static_cast<uint32_t>(x >> 1)) & 0x1FFFF];
                put256(x, (x & 1) ? b & 15 : b >> 4, 0);
            }
            break;
        }
        case Mode::Graphic5: {
            const uint32_t row = ((regs_[2] & 0x60) << 10) | static_cast<uint32_t>(vy) << 7;
            for (int x = 0; x < 512; ++x) {
                const uint8_t b = vram_[(row | static_cast<uint32_t>(x >> 2)) & 0x1FFFF];
                const int ci = (b >> ((3 - (x & 3)) * 2)) & 3;
                if (ci) bg[x] = pal(ci), solid[x] = true, idx[x] = static_cast<uint8_t>(ci);
            }
            break;
        }
        case Mode::Graphic6: {
            const uint32_t row = ((regs_[2] & 0x20) << 11) | static_cast<uint32_t>(vy) << 8;
            for (int x = 0; x < 512; ++x) {
                const uint8_t b = vram_[(row | static_cast<uint32_t>(x >> 1)) & 0x1FFFF];
                const int ci = (x & 1) ? b & 15 : b >> 4;
                if (ci) bg[x] = pal(ci), solid[x] = true, idx[x] = static_cast<uint8_t>(ci);
            }
            break;
        }
        case Mode::Graphic7: {
            const uint32_t row = ((regs_[2] & 0x20) << 11) | static_cast<uint32_t>(vy) << 8;
            for (int x = 0; x < 256; ++x) {
                const uint8_t b = vram_[(row | static_cast<uint32_t>(x)) & 0x1FFFF];
                bg[x * 2] = bg[x * 2 + 1] = g7(b);
                solid[x * 2] = solid[x * 2 + 1] = true;
                idx[x * 2] = idx[x * 2 + 1] = b;
            }
            break;
        }
        }
        if (m != Mode::Text1 && m != Mode::Text2 && !(regs_[8] & 0x02)) {
            const bool mode2 = !tms_ && m != Mode::Graphic1 && m != Mode::Graphic2 && m != Mode::Multicolor;
            if (mode2) spritesMode2(vy, spr, sprNum);
            else spritesMode1(tms_ ? y : vy, spr, sprNum);
        }
    }

    const bool out512 = f.width == 512;
    const int w = out512 ? 512 : 256;
    for (int x = 0; x < w; ++x) {
        const int b = out512 ? x : x * 2;  // the background's dot
        const int s = out512 ? x >> 1 : x;  // the sprites'
        const size_t i = static_cast<size_t>(y) * VideoFrame::kMaxWidth + static_cast<size_t>(x);
        uint32_t top = backdrop;
        Pixel topInfo{};
        f.planeA[i] = 0;
        f.planeAInfo[i] = Pixel{};
        if (solid[b]) {
            const Pixel p{idx[b], Layer::Back, false, Shade::Normal, src[b]};
            f.planeB[i] = bg[b];
            f.planeBInfo[i] = p;
            top = bg[b];
            topInfo = p;
        } else {
            f.planeB[i] = 0;
            f.planeBInfo[i] = Pixel{};
        }
        if (spr[s]) {
            const int ci = spr[s] - 1;
            const uint32_t c = m == Mode::Graphic7 ? g7(kG7Sprite[ci]) : pal(ci);
            const Pixel p{static_cast<uint8_t>(16 + ci), Layer::Sprite, false, Shade::Normal, sprNum[s]};
            f.sprites[i] = c;
            f.spriteInfo[i] = p;
            top = c;
            topInfo = p;
        } else {
            f.sprites[i] = 0;
            f.spriteInfo[i] = Pixel{};
        }
        f.rgba[i] = top;
        f.info[i] = topInfo;
    }
}

// The commands, done at once (but for the CPU's transfers, a byte or dot at a time).

int V9938::pixelsPerByte() const {
    switch (mode()) {
    case Mode::Graphic4:
    case Mode::Graphic6: return 2;
    case Mode::Graphic5: return 4;
    default: return 1;
    }
}

int V9938::widthOf() const {
    const Mode m = mode();
    return m == Mode::Graphic5 || m == Mode::Graphic6 ? 512 : 256;
}

uint32_t V9938::pixelAddress(int x, int y) const {
    switch (mode()) {
    case Mode::Graphic4: return (static_cast<uint32_t>(y & 1023) << 7 | static_cast<uint32_t>((x & 255) >> 1)) & 0x1FFFF;
    case Mode::Graphic5: return (static_cast<uint32_t>(y & 1023) << 7 | static_cast<uint32_t>((x & 511) >> 2)) & 0x1FFFF;
    case Mode::Graphic6: return (static_cast<uint32_t>(y & 511) << 8 | static_cast<uint32_t>((x & 511) >> 1)) & 0x1FFFF;
    default: return (static_cast<uint32_t>(y & 511) << 8 | static_cast<uint32_t>(x & 255)) & 0x1FFFF;
    }
}

uint8_t V9938::point(int x, int y) const {
    const uint8_t b = vram_[pixelAddress(x, y)];
    switch (pixelsPerByte()) {
    case 2: return (x & 1) ? b & 15 : b >> 4;
    case 4: return (b >> ((3 - (x & 3)) * 2)) & 3;
    default: return b;
    }
}

void V9938::pset(int x, int y, uint8_t color, int op) {
    const int ppb = pixelsPerByte();
    const uint8_t mask = ppb == 1 ? 0xFF : ppb == 2 ? 0x0F : 0x03;
    color &= mask;
    if ((op & 8) && color == 0) return;  // the T operations leave colour 0 out
    const uint8_t d = point(x, y);
    uint8_t c;
    switch (op & 7) {
    case 1: c = color & d; break;
    case 2: c = color | d; break;
    case 3: c = color ^ d; break;
    case 4: c = static_cast<uint8_t>(~color & mask); break;
    default: c = color; break;
    }
    uint8_t& b = vram_[pixelAddress(x, y)];
    switch (ppb) {
    case 2: b = (x & 1) ? static_cast<uint8_t>((b & 0xF0) | c) : static_cast<uint8_t>((b & 0x0F) | c << 4); break;
    case 4: {
        const int shift = (3 - (x & 3)) * 2;
        b = static_cast<uint8_t>((b & ~(3 << shift)) | c << shift);
        break;
    }
    default: b = c; break;
    }
}

void V9938::command(uint8_t value) {
    const int op = value >> 4, logop = value & 15;
    const int sx = (regs_[32] | regs_[33] << 8) & 511, sy = (regs_[34] | regs_[35] << 8) & 1023;
    const int dx = (regs_[36] | regs_[37] << 8) & 511, dy = (regs_[38] | regs_[39] << 8) & 1023;
    const int width = widthOf();
    int nx = (regs_[40] | regs_[41] << 8) & 1023, ny = (regs_[42] | regs_[43] << 8) & 1023;
    if (nx == 0) nx = width;
    if (ny == 0) ny = 1024;
    const int arg = regs_[45];
    const int dix = (arg & 4) ? -1 : 1, diy = (arg & 8) ? -1 : 1;
    const int ppb = pixelsPerByte();
    const auto setY = [&](int r, int v) {
        regs_[r] = static_cast<uint8_t>(v);
        regs_[r + 1] = static_cast<uint8_t>((v >> 8) & 3);
    };
    cmd_.active = false;
    status_[2] &= ~0x10;
    switch (op) {
    case 0: break;  // STOP
    case 4: status_[7] = point(sx, sy); break;  // POINT
    case 5: pset(dx, dy, regs_[44], logop); break;  // PSET
    case 6: {  // SRCH: along x from SX for a dot of the colour (or not of it)
        const bool ne = (arg & 2) != 0;
        for (int x = sx; x >= 0 && x < width; x += dix) {
            if ((point(x, sy) == (regs_[44] & (ppb == 1 ? 0xFF : ppb == 2 ? 15 : 3))) != ne) {
                status_[2] |= 0x10;
                status_[8] = static_cast<uint8_t>(x);
                status_[9] = static_cast<uint8_t>(x >> 8);
                break;
            }
        }
        break;
    }
    case 7: {  // LINE: NX along the major axis, NY along the minor
        const int maj = (regs_[40] | regs_[41] << 8) & 1023, min = (regs_[42] | regs_[43] << 8) & 1023;
        int x = dx, y = dy, err = 0;
        for (int i = 0; i <= maj; ++i) {
            pset(x, y, regs_[44], logop);
            if (arg & 1) y += diy;
            else x += dix;
            err += min;
            if (err * 2 >= maj && maj) {
                err -= maj;
                if (arg & 1) x += dix;
                else y += diy;
            }
        }
        setY(38, y & 1023);
        break;
    }
    case 8:  // LMMV
    case 9: {  // LMMM
        int ys = sy, yd = dy;
        for (int r = 0; r < ny; ++r, ys += diy, yd += diy) {
            int xs = sx, xd = dx;
            for (int c = 0; c < nx && xd >= 0 && xd < width && xs >= 0 && xs < width; ++c, xs += dix, xd += dix)
                pset(xd, yd, op == 8 ? regs_[44] : point(xs, ys), logop);
        }
        if (op == 9) setY(34, ys & 1023);
        setY(38, yd & 1023);
        break;
    }
    case 12:  // HMMV
    case 13:  // HMMM
    case 14: {  // YMMM: from SY to DY, from DX to the edge
        const int bw = width / ppb;
        const int bx = dx / ppb;
        int bsx = (op == 14 ? dx : sx) / ppb;
        int bn = op == 14 ? (dix > 0 ? bw - bx : bx + 1) : nx / ppb;
        if (bn == 0) bn = 1;
        int ys = sy, yd = dy;
        for (int r = 0; r < ny; ++r, ys += diy, yd += diy) {
            int xs = bsx, xd = bx;
            // (HMMV has no source: SX, whatever is left in it, does not stop it.)
            for (int c = 0; c < bn && xd >= 0 && xd < bw && (op == 12 || (xs >= 0 && xs < bw)); ++c, xs += dix, xd += dix) {
                const uint8_t v = op == 12 ? regs_[44] : vram_[pixelAddress(xs * ppb, ys)];
                vram_[pixelAddress(xd * ppb, yd)] = v;
            }
        }
        if (op != 12) setY(34, ys & 1023);
        setY(38, yd & 1023);
        break;
    }
    case 10:  // LMCM: to the CPU through S7
    case 11:  // LMMC: from the CPU through R44
    case 15: {  // HMMC
        cmd_.active = true;
        cmd_.op = static_cast<uint8_t>(op);
        const bool bytes = op == 15;
        cmd_.sx = op == 10 ? sx : dx;
        cmd_.x = cmd_.sx;
        cmd_.y = op == 10 ? sy : dy;
        cmd_.nx = bytes ? (nx / ppb ? nx / ppb : 1) : nx;
        cmd_.ny = ny;
        cmd_.count = cmd_.nx;
        cmd_.err = logop;
        if (bytes) cmd_.x /= ppb, cmd_.sx /= ppb;
        if (op == 10) status_[7] = commandRead();
        else commandData(regs_[44]);
        break;
    }
    default: break;
    }
}

void V9938::stepCommand() {
    const int dix = (regs_[45] & 4) ? -1 : 1, diy = (regs_[45] & 8) ? -1 : 1;
    cmd_.x += dix;
    if (--cmd_.count > 0) return;
    cmd_.count = cmd_.nx;
    cmd_.x = cmd_.sx;
    cmd_.y += diy;
    const int reg = cmd_.op == 10 ? 34 : 38;
    regs_[reg] = static_cast<uint8_t>(cmd_.y);
    regs_[reg + 1] = static_cast<uint8_t>((cmd_.y >> 8) & 3);
    if (--cmd_.ny <= 0) cmd_.active = false;
}

void V9938::commandData(uint8_t value) {
    if (!cmd_.active) return;
    if (cmd_.op == 15) {
        const int ppb = pixelsPerByte();
        vram_[pixelAddress(cmd_.x * ppb, cmd_.y)] = value;
    } else if (cmd_.op == 11) {
        pset(cmd_.x, cmd_.y, value, cmd_.err);
    } else {
        return;
    }
    stepCommand();
}

uint8_t V9938::commandRead() {
    if (!cmd_.active) return status_[7];
    const uint8_t v = point(cmd_.x, cmd_.y);
    stepCommand();
    return v;
}

}  // namespace plummsx
