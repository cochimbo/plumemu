// The HuC6270 (VDC): the PC Engine's video chip. 64 KB of VRAM, one background of 8x8
// tiles in 16 colours from sixteen palettes, 64 sprites of 16 to 32 by 16 to 64 pixels
// (16 cells of 16 pixels a line), the raster compare and vertical blank interrupts, and
// two DMAs (VRAM to VRAM, and VRAM to the sprite table). At 0x1FE000-0x1FE3FF (mirrored
// every 4 bytes), its wait state counted by the processor.
//
// Line by line: the machine calls startFrame() at the VCE's vertical sync, then each
// line startLine() before running the processor through it and renderLine() after, so a
// raster interrupt's changes to the scroll and the registers show on the line it is for.
#pragma once

#include <cstdint>

#include "core/video_frame.h"

namespace plumpce {

class HuC6260;

class HuC6270 {
public:
    // The status bits (a read of 0x0000), each with its interrupt enable.
    enum Status : uint8_t { Collision = 0x01, Overflow = 0x02, Raster = 0x04, SatbDone = 0x08, DmaDone = 0x10, VBlank = 0x20 };
    static constexpr int kVramWords = 0x8000;
    // The frame the machine shows: the VCE's lines from 20 (where a game's display starts
    // with the usual sync widths, VSW 2 and VDS 15), 240 of them.
    static constexpr int kFirstLine = 20;
    static constexpr int kLines = 240;

    struct State {
        uint16_t vram[kVramWords] = {};
        uint16_t sat[256] = {};  // the sprite table, as the SATB DMA copied it
        uint16_t reg[32] = {};   // the 20 registers (the rest read as 0)
        uint8_t ar = 0;          // the register 0x0002/0x0003 reach
        uint8_t status = 0;
        uint16_t readBuffer = 0;  // VRAM at MARR, fetched ahead
        uint8_t writeLatch = 0;   // VWR's low byte, until the high one
        uint8_t satbPending = 0;  // a write to SATB: copy the table at the next vertical blank
        // The vertical counter: lines since the vertical sync, the first display line and
        // the line after the last, the raster counter (64 on the first display line).
        int16_t line = 0, displayStart = 0, displayEnd = 0;
        int16_t raster = 0;
        uint16_t yOffset = 0;      // the background's line, BYR at the display's start
        uint8_t firstDisplayLine = 0;
        uint8_t inDisplay = 0;
        int16_t width = 256;       // of the frame being drawn
    };

    template <class Ar>
    void serialize(Ar& ar) {
        State& s = st_;
        ar(s.vram, s.sat, s.reg, s.ar, s.status, s.readBuffer, s.writeLatch, s.satbPending, s.line, s.displayStart,
           s.displayEnd, s.raster, s.yOffset, s.firstDisplayLine, s.inDisplay, s.width);
    }

    explicit HuC6270(HuC6260& vce) : vce_(vce) {}

    void reset();
    uint8_t read(uint32_t address);
    void write(uint32_t address, uint8_t value);

    void startFrame();
    void startLine();
    // Draws the current line into the frame, when it is one the frame shows (`vceLine`
    // is the line since the vertical sync), and moves the counter on.
    void renderLine(int vceLine, plum::VideoFrame* frame);

    // The interrupt line to the processor's IRQ1.
    bool irq() const;
    // Pixels across the display (HDR's width), 8 to 512.
    int displayWidth() const;

    State& state() { return st_; }
    const State& state() const { return st_; }

private:
    void writeRegister(bool high, uint8_t value);
    void vramDma();
    void satbDma();
    // One line of the sprites: per pixel, palette * 16 + colour (0 none), its priority
    // over the background and its sprite's number.
    void spriteLine(int width, uint8_t* color, uint8_t* front, uint8_t* number);
    int increment() const;

    HuC6260& vce_;
    State st_;
};

}  // namespace plumpce
