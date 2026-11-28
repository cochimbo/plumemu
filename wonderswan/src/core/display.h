// The WonderSwan's display chip: a 224 x 144 LCD with two scrolling screens of 8x8 tiles
// (SCR1 at the back, SCR2 in front, which can be cut to a window) and 128 sprites, drawn
// from the console's own RAM. The WonderSwan shows 8 shades of grey picked from 16; the
// WonderSwan Color, in its colour modes, 16 palettes of 16 colours of 12 bits each (in
// RAM at 0xFE00), with tiles of 2 or 4 bits per pixel.
#pragma once

#include <cstdint>

#include "core/video_frame.h"

namespace plumws {

class Display {
public:
    static constexpr int kWidth = 224, kHeight = 144;
    // Lines in a frame by default (port 0x16 + 1): 75.47 frames a second.
    static constexpr int kLines = 159;

    // Its ports (0x00-0x3F and 0x60, as the console decodes them).
    enum Port : uint8_t {
        DispCtrl = 0x00, BackColor = 0x01, LineCur = 0x02, LineCmp = 0x03, SprBase = 0x04, SprFirst = 0x05,
        SprCount = 0x06, MapBase = 0x07, Scr2WinX0 = 0x08, Scr2WinY0 = 0x09, Scr2WinX1 = 0x0A, Scr2WinY1 = 0x0B,
        SprWinX0 = 0x0C, SprWinY0 = 0x0D, SprWinX1 = 0x0E, SprWinY1 = 0x0F, Scr1X = 0x10, Scr1Y = 0x11,
        Scr2X = 0x12, Scr2Y = 0x13, LcdCtrl = 0x14, LcdIcons = 0x15, LcdVTotal = 0x16, LcdVSync = 0x17,
        ShadePool = 0x1C, MonoPalettes = 0x20, DispMode = 0x60
    };

    struct State {
        uint8_t port[0x40] = {};
        uint8_t mode = 0;  // port 0x60
        uint8_t line = 0;
        // The sprite table as it was copied at the start of the last vertical blank.
        uint8_t sprites[128 * 4] = {};
        uint8_t spriteCount = 0;
    };

    template <class Ar>
    void serialize(Ar& ar) {
        ar(st_.port, st_.mode, st_.line, st_.sprites, st_.spriteCount);
    }

    // `ram` is the console's RAM (64 KB on the Color, of which a WonderSwan has the first 16).
    Display(const uint8_t* ram, bool color) : ram_(ram), color_(color) { reset(); }

    void reset();
    void setColor(bool color) { color_ = color; }
    bool color() const { return color_; }

    uint8_t read(uint8_t port) const;
    void write(uint8_t port, uint8_t value);

    // The colour modes (port 0x60 bit 7), only on the Color.
    bool colorMode() const { return color_ && (st_.mode & 0x80); }
    bool fourBits() const { return colorMode() && (st_.mode & 0x40); }
    bool packed() const { return fourBits() && (st_.mode & 0x20); }

    // The line being drawn (port 0x02), 0 at the top; the machine moves it on.
    int line() const { return st_.line; }
    void setLine(int line) { st_.line = static_cast<uint8_t>(line); }
    int linesPerFrame() const { return st_.port[LcdVTotal] < 143 ? kLines : st_.port[LcdVTotal] + 1; }

    // Copies the sprite table from RAM, as the chip does at the start of the vertical blank.
    void latchSprites();
    // Draws line `y` (0-143) of `frame`, with its layers apart.
    void renderLine(int y, plum::VideoFrame& frame);

    // A colour as 0xAARRGGBB: of palette `palette` (0-15), its entry `index` (0-15).
    uint32_t paletteColor(int palette, int index) const;

    State& state() { return st_; }
    const State& state() const { return st_; }

private:
    // A tile's pixel (its colour index), its row and column already flipped.
    int tilePixel(int tile, int row, int col) const;
    bool transparent(int palette, int index) const { return index == 0 && (fourBits() || (palette & 4)); }
    uint32_t shade(int pool) const;

    const uint8_t* ram_;
    bool color_;
    State st_;
};

}  // namespace plumws
