// Yamaha's V9938, the MSX2's picture chip, which the MSX's TMS9918A grew into; set as a
// TMS9918A (setTms) it is the MSX's: its 16 KB, its fixed colours, its four modes and its
// sprites. As a V9938: 128 KB, a palette of 16 of 512 colours, the bitmap modes (Graphic 4
// to 7, of 256 or 512 pixels by 192 or 212 lines), 80-column text, sprite mode 2 (eight on
// a line, a colour for each line), vertical scroll, the line interrupt, and the commands
// that move and draw in its memory (done at once).
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/video_frame.h"

namespace plummsx {

class V9938 {
public:
    static constexpr int kLines = 262;  // NTSC
    static constexpr int kVramSize = 0x20000;

    void reset();
    // The MSX's TMS9918A (16 KB, its own colours) or the MSX2's V9938.
    void setTms(bool tms) { tms_ = tms; }
    bool tms() const { return tms_; }

    // Ports 0x98 (data), 0x99 (control and status), 0x9A (palette), 0x9B (registers in turn).
    uint8_t readData();
    void writeData(uint8_t value);
    uint8_t readStatus();
    void writeControl(uint8_t value);
    void writePalette(uint8_t value);
    void writeIndirect(uint8_t value);

    // Runs line `line` of the frame: draws it if it is in the picture (and `draw`), and sets
    // the flags (the line interrupt, the frame's at its end).
    void runLine(int line, bool draw, plum::VideoFrame& f);
    // The chip's interrupt output.
    bool irq() const;
    // Lines of picture: 192 or 212.
    int height() const { return (!tms_ && (regs_[9] & 0x80)) ? 212 : 192;}

    void setUnlimitedSprites(bool on) { unlimitedSprites_ = on; }
    uint8_t reg(int r) const { return regs_[r & 63]; }
    const uint8_t* vram() const { return vram_; }
    uint8_t* vram() { return vram_; }
    uint32_t color(int index) const { return palette_[index & 15]; }

    template <class Ar>
    void state(Ar& ar) {
        ar(vram_, regs_, status_, addr_, latch_, second_, buffer_, palLatch_, palSecond_, paletteRaw_, lineIrq_, frameIrq_, line_);
        ar(cmd_.active, cmd_.op, cmd_.x, cmd_.y, cmd_.nx, cmd_.ny, cmd_.count, cmd_.sx, cmd_.dx, cmd_.err);
        if constexpr (Ar::kLoading) cachePalette();
    }

private:
    enum class Mode { Text1, Text2, Multicolor, Graphic1, Graphic2, Graphic3, Graphic4, Graphic5, Graphic6, Graphic7 };
    Mode mode() const;
    bool bitmap() const;
    void setRegister(int r, uint8_t value);
    void cachePalette();
    void renderLine(int y, plum::VideoFrame& f);
    // Sprites of line y (the line in VRAM after the vertical scroll): colour index + 1 (0
    // none), and their numbers.
    void spritesMode1(int y, uint8_t* color, uint8_t* number);
    void spritesMode2(int y, uint8_t* color, uint8_t* number);

    // The commands.
    void command(uint8_t value);
    void commandData(uint8_t value);  // the CPU's next byte, written to R44
    uint8_t commandRead();             // the next byte read through S7
    int pixelsPerByte() const;
    int widthOf() const;
    uint32_t pixelAddress(int x, int y) const;
    uint8_t point(int x, int y) const;
    void pset(int x, int y, uint8_t color, int op);
    void writeLogical(uint8_t color);  // LMMC's next dot
    void writeByte(uint8_t value);     // HMMC's next byte
    void stepCommand();

    uint8_t vram_[kVramSize] = {};
    uint8_t regs_[64] = {};
    uint8_t status_[10] = {};
    uint32_t addr_ = 0;
    uint8_t latch_ = 0;
    bool second_ = false;
    uint8_t buffer_ = 0;
    uint8_t palLatch_ = 0;
    bool palSecond_ = false;
    uint16_t paletteRaw_[16] = {};
    uint32_t palette_[16] = {};
    bool lineIrq_ = false;
    bool frameIrq_ = false;
    int32_t line_ = 0;   // the line being run
    bool hr_ = false;    // the horizontal blank's flag, as read (it comes and goes)
    bool tms_ = false;
    bool unlimitedSprites_ = false;

    struct Command {
        bool active = false;  // a transfer with the CPU (HMMC, LMMC, LMCM) is under way
        uint8_t op = 0;
        int32_t x = 0, y = 0;   // where the next dot or byte goes
        int32_t nx = 0, ny = 0;
        int32_t count = 0;      // dots or bytes left on this row
        int32_t sx = 0, dx = 0; // the rows' first x (source, destination)
        int32_t err = 0;
    } cmd_;
};

}  // namespace plummsx
