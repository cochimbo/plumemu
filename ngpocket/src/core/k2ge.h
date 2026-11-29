// The K2GE, the Neo Geo Pocket Color's picture chip (also the K1GE of the black and white
// Neo Geo Pocket, which it runs in its compatibility mode): 160 x 152 pixels, two scroll
// planes of 32 x 32 tiles, 64 sprites of 8 x 8 that can chain to the one before, a window
// with a colour around it, and 2-bit tiles from 512 in character RAM. Its registers and
// memory are the CPU's 0x8000-0xBFFF.
#pragma once

#include <cstdint>

#include "core/video_frame.h"

namespace plumngp {

class K2ge {
public:
    static constexpr int kWidth = 160;
    static constexpr int kHeight = 152;

    void reset();
    uint8_t read(uint32_t address) const;
    void write(uint32_t address, uint8_t value);
    // The registers as the simulated BIOS leaves them, for a colour game or a black and
    // white one (which then runs in K1GE mode, in greys).
    void bootAs(bool color);

    // The line the chip is on (0x8009) and whether it is in the vertical blank (0x8010).
    void setLine(int line) { line_ = static_cast<uint8_t>(line); }
    void setBlank(bool vblank) { vblank_ = vblank; }
    int linesPerFrame() const { return (vram_[0x0006] < 152 ? 152 : vram_[0x0006]) + 1; }
    bool hblankIrq() const { return vram_[0x0000] & 0x40; }
    bool vblankIrq() const { return vram_[0x0000] & 0x80; }
    bool monoMode() const { return vram_[0x07E2] & 0x80; }

    void renderLine(int y, plum::VideoFrame& f) const;

    uint8_t* memory() { return vram_; }

    template <class Ar>
    void state(Ar& ar) {
        ar(vram_, line_, vblank_);
    }

private:
    uint32_t color(int index) const;  // a colour of the palette RAM (0x8200), 0xAARRGGBB
    uint32_t grey(int shade) const;   // a K1GE shade, 0 lightest
    // The 2-bit pixel `x` of row `row` of a tile.
    int tilePixel(int tile, int row, int x) const {
        const int at = 0x2000 + tile * 16 + row * 2;
        const int word = vram_[at] | vram_[at + 1] << 8;
        return (word >> ((7 - x) * 2)) & 3;
    }

    uint8_t vram_[0x4000] = {};  // 0x8000-0xBFFF as written
    uint8_t line_ = 0;
    bool vblank_ = false;
};

}  // namespace plumngp
