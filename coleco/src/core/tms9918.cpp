// The TMS9918A's ports and its lines.
#include "tms9918.h"

#include <cstring>

namespace plumcv {

namespace {
// Its colours, as the chip makes them (0 is transparent: the backdrop shows).
constexpr uint32_t kPalette[16] = {0xFF000000, 0xFF000000, 0xFF21C842, 0xFF5EDC78, 0xFF5455ED, 0xFF7D76FC,
                                   0xFFD4524D, 0xFF42EBF5, 0xFFFC5554, 0xFFFF7978, 0xFFD4C154, 0xFFE6CE80,
                                   0xFF21B03B, 0xFFC95BBA, 0xFFCCCCCC, 0xFFFFFFFF};
}  // namespace

uint32_t Tms9918::palette(int index) { return kPalette[index & 15]; }

void Tms9918::reset() {
    std::memset(regs_, 0, sizeof regs_);
    status_ = 0;
    addr_ = 0;
    latch_ = 0;
    second_ = false;
    buffer_ = 0;
}

uint8_t Tms9918::readData() {
    second_ = false;
    const uint8_t v = buffer_;
    buffer_ = vram_[addr_];
    addr_ = (addr_ + 1) & 0x3FFF;
    return v;
}

void Tms9918::writeData(uint8_t value) {
    second_ = false;
    vram_[addr_] = value;
    buffer_ = value;
    addr_ = (addr_ + 1) & 0x3FFF;
}

uint8_t Tms9918::readStatus() {
    const uint8_t s = status_;
    status_ &= 0x1F;
    second_ = false;
    return s;
}

void Tms9918::writeControl(uint8_t value) {
    if (!second_) {
        latch_ = value;
        second_ = true;
        addr_ = static_cast<uint16_t>((addr_ & 0x3F00) | value);
        return;
    }
    second_ = false;
    if (value & 0x80) {
        regs_[value & 7] = latch_;
        return;
    }
    addr_ = static_cast<uint16_t>((value & 0x3F) << 8 | latch_);
    if (!(value & 0x40)) {  // a read: the chip fetches the first byte ahead
        buffer_ = vram_[addr_];
        addr_ = (addr_ + 1) & 0x3FFF;
    }
}

void Tms9918::runLine(int line, bool draw, plum::VideoFrame& f) {
    if (line < kHeight) {
        if (draw || (regs_[1] & 0x40)) renderLine(line, draw, f);  // the sprite flags need the line even unseen
    } else if (line == kHeight) {
        status_ |= 0x80;
    }
}

void Tms9918::spriteLine(int y, uint8_t* color, uint8_t* number) {
    std::memset(color, 0, kWidth);
    std::memset(number, 0, kWidth);
    bool taken[kWidth] = {};
    const int attr = (regs_[5] & 0x7F) << 7, patterns = (regs_[6] & 7) << 11;
    const int size = (regs_[1] & 2) ? 16 : 8, mag = regs_[1] & 1, height = size << mag;
    int count = 0, last = 0;
    for (int s = 0; s < 32; ++s) {
        last = s;
        const uint8_t* a = &vram_[(attr + s * 4) & 0x3FFF];
        if (a[0] == 208) break;
        const int top = (a[0] > 0xE0 ? a[0] - 256 : a[0]) + 1;
        const int d = y - top;
        if (d < 0 || d >= height) continue;
        if (++count > 4) {
            if (!(status_ & 0x40)) status_ = static_cast<uint8_t>((status_ & 0xA0) | 0x40 | s);
            if (!unlimitedSprites_) break;
        }
        const int x0 = (a[3] & 0x80) ? a[1] - 32 : a[1];
        const int c = a[3] & 15;
        const int name = size == 16 ? (a[2] & 0xFC) : a[2];
        const int row = d >> mag;
        const int base = patterns + name * 8 + row;
        for (int px = 0; px < (size << mag); ++px) {
            const int col = px >> mag;
            const uint8_t bits = vram_[(base + (col >= 8 ? 16 : 0)) & 0x3FFF];
            if (!((bits << (col & 7)) & 0x80)) continue;
            const int x = x0 + px;
            if (x < 0 || x >= kWidth) continue;
            if (taken[x]) {
                if (count <= 4) status_ |= 0x20;
                continue;
            }
            taken[x] = true;
            if (c) {
                color[x] = static_cast<uint8_t>(c);
                number[x] = static_cast<uint8_t>(s);
            }
        }
    }
    if (!(status_ & 0x40)) status_ = static_cast<uint8_t>((status_ & 0xE0) | last);
}

void Tms9918::renderLine(int y, bool draw, plum::VideoFrame& f) {
    using plum::Layer;
    using plum::Pixel;
    using plum::Shade;
    using plum::VideoFrame;
    if (y == 0) {
        f.width = kWidth;
        f.height = kHeight;
        f.aspectLines = kHeight;
        f.screenAspect = 0;
        f.oneBackground = true;
        f.interlaced = false;
        f.wideLeft = f.wideRight = 0;
    }
    const int backdropIndex = regs_[7] & 15;
    const uint32_t backdrop = kPalette[backdropIndex];
    f.backdrop[static_cast<size_t>(y)] = backdrop;
    const bool on = (regs_[1] & 0x40) != 0;
    f.lines[static_cast<size_t>(y)] = {0, 0, on};

    uint8_t tile[kWidth];  // the background's colour index at each column (0 transparent)
    uint16_t source[kWidth];
    std::memset(tile, 0, sizeof tile);
    std::memset(source, 0, sizeof source);
    uint8_t spr[kWidth], sprNum[kWidth];
    std::memset(spr, 0, sizeof spr);
    std::memset(sprNum, 0, sizeof sprNum);

    const bool text = (regs_[1] & 0x10) != 0, multi = (regs_[1] & 0x08) != 0, g2 = (regs_[0] & 0x02) != 0;
    if (on) {
        const int names = (regs_[2] & 0x0F) << 10;
        if (text) {
            const int patterns = (regs_[4] & 7) << 11;
            const int fg = regs_[7] >> 4, bg = regs_[7] & 15;
            for (int c = 0; c < 40; ++c) {
                const int name = vram_[names + (y >> 3) * 40 + c];
                const uint8_t bits = vram_[patterns + name * 8 + (y & 7)];
                for (int p = 0; p < 6; ++p) {
                    const int x = 8 + c * 6 + p;
                    tile[x] = static_cast<uint8_t>((bits << p) & 0x80 ? fg : bg);
                    source[x] = static_cast<uint16_t>(name);
                }
            }
        } else {
            for (int c = 0; c < 32; ++c) {
                const int name = vram_[names + (y >> 3) * 32 + c];
                uint8_t bits, colors;
                int number = name;
                if (multi) {
                    const int patterns = (regs_[4] & 7) << 11;
                    const uint8_t b = vram_[(patterns + name * 8 + ((y >> 5) & 3) * 2 + ((y >> 2) & 1)) & 0x3FFF];
                    bits = 0xF0;
                    colors = b;
                } else if (g2) {
                    number = name | (y >> 6) << 8;
                    const int pg = ((regs_[4] & 4) << 11) + ((number & ((regs_[4] & 3) << 8 | 0xFF)) << 3) + (y & 7);
                    const int ct = ((regs_[3] & 0x80) << 6) + ((number & ((regs_[3] & 0x7F) << 3 | 7)) << 3) + (y & 7);
                    bits = vram_[pg & 0x3FFF];
                    colors = vram_[ct & 0x3FFF];
                } else {
                    bits = vram_[((regs_[4] & 7) << 11) + name * 8 + (y & 7)];
                    colors = vram_[(regs_[3] << 6) + (name >> 3)];
                }
                for (int p = 0; p < 8; ++p) {
                    const int x = c * 8 + p;
                    tile[x] = static_cast<uint8_t>((bits << p) & 0x80 ? colors >> 4 : colors & 15);
                    source[x] = static_cast<uint16_t>(number);
                }
            }
            spriteLine(y, spr, sprNum);
        }
    }
    if (!draw) return;

    for (int x = 0; x < kWidth; ++x) {
        const size_t i = static_cast<size_t>(y) * VideoFrame::kMaxWidth + static_cast<size_t>(x);
        uint32_t top = backdrop;
        Pixel topInfo{};
        f.planeA[i] = 0;
        f.planeAInfo[i] = Pixel{};
        if (tile[x]) {
            const uint32_t c = kPalette[tile[x]];
            const Pixel p{tile[x], Layer::Back, false, Shade::Normal, source[x]};
            f.planeB[i] = c;
            f.planeBInfo[i] = p;
            top = c;
            topInfo = p;
        } else {
            f.planeB[i] = 0;
            f.planeBInfo[i] = Pixel{};
        }
        if (spr[x]) {
            const uint32_t c = kPalette[spr[x]];
            const Pixel p{static_cast<uint8_t>(16 + spr[x]), Layer::Sprite, false, Shade::Normal, sprNum[x]};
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

}  // namespace plumcv
