// The Texas Instruments TMS9918A, the picture chip of the ColecoVision and of the MSX (the
// MSX2's V9938 starts from it): 16 KB of its own memory, eight registers, the four modes
// (Graphics I and II, Multicolor and Text) of 32 x 24 characters of 8 x 8 (40 x 24 of 6 x 8
// in Text) and 32 sprites of one colour, four on a line, in its 15 colours. 256 x 192
// pixels; the frame's interrupt at the end of them.
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/video_frame.h"

namespace plumcv {

class Tms9918 {
public:
    static constexpr int kWidth = 256;
    static constexpr int kHeight = 192;
    static constexpr int kLines = 262;  // NTSC; 313 on a PAL console

    void reset();

    // The two ports: data (even) and control (odd).
    uint8_t readData();
    void writeData(uint8_t value);
    uint8_t readStatus();  // clears the frame flag and the interrupt, the collision and the 5th sprite
    void writeControl(uint8_t value);

    // The line about to be drawn, from 0. At line kHeight the frame flag is set.
    void runLine(int line, bool draw, plum::VideoFrame& f);
    // The chip's interrupt output: the frame flag with the interrupts enabled.
    bool irq() const { return (status_ & 0x80) && (regs_[1] & 0x20); }

    // Draws every sprite on a line instead of only four (the flags stay as on the chip).
    void setUnlimitedSprites(bool on) { unlimitedSprites_ = on; }

    uint8_t reg(int r) const { return regs_[r & 7]; }
    const uint8_t* vram() const { return vram_; }
    uint8_t* vram() { return vram_; }
    static uint32_t palette(int index);  // 0xFFRRGGBB; 0 (transparent) as black

    template <class Ar>
    void state(Ar& ar) {
        ar(vram_, regs_, status_, addr_, latch_, second_, buffer_);
    }

private:
    void renderLine(int y, bool draw, plum::VideoFrame& f);
    // The sprites on line y: their colour index (0 none) and number at each column, and the
    // flags they set.
    void spriteLine(int y, uint8_t* color, uint8_t* number);

    uint8_t vram_[0x4000] = {};
    uint8_t regs_[8] = {};
    uint8_t status_ = 0;
    uint16_t addr_ = 0;
    uint8_t latch_ = 0;    // the control port's first byte
    bool second_ = false;  // the next control byte is the second
    uint8_t buffer_ = 0;   // the read-ahead
    bool unlimitedSprites_ = false;
};

}  // namespace plumcv
