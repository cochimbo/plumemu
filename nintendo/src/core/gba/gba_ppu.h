#pragma once

#include <array>
#include <cstdint>

#include "core/state_io.h"
#include "core/video_frame.h"

namespace plumnin::gba {

constexpr int kScreenWidth = 240, kScreenHeight = 160;
constexpr int kCyclesPerLine = 1232, kHdrawCycles = 960, kLines = 228;
constexpr int kCyclesPerFrame = kCyclesPerLine * kLines;  // 280896

// The picture: four backgrounds (tiled, rotated and scaled, or a bitmap, as the mode
// says), 128 sprites, two windows and the sprites' one, and the colour effects. Each
// line is drawn whole, when its horizontal blank starts.
class Ppu {
public:
    void reset();
    void setFrame(plum::VideoFrame* frame) { frame_ = frame; }
    void setDrawing(bool on) { drawing_ = on; }

    // The registers 04000000-04000057, a byte at a time.
    uint8_t read(uint32_t offset) const;
    void write(uint32_t offset, uint8_t value);

    // Draws line `y` (0-159) into the frame.
    void renderLine(int y);
    static constexpr int kPlaneNone = 0, kPlaneFront = 1, kPlaneBack = 2;
    int scenery(const bool on[4], const bool affine[4], const int prio[4], int backBg) const;
    // The vertical blank: the rotated backgrounds start from their registers again.
    void vblank();
    // Blanks the frame when nothing was drawn (forced blank is drawn as white lines).
    bool inBitmapMode() const { return (dispcnt() & 7) >= 3; }

    std::array<uint8_t, 0x18000> vram{};
    std::array<uint8_t, 0x400> palette{};
    std::array<uint8_t, 0x400> oam{};

    template <class Ar>
    void state(Ar& ar) {
        ar(vram, palette, oam, io_, refX_, refY_);
    }

private:
    uint16_t reg16(uint32_t offset) const { return static_cast<uint16_t>(io_[offset] | io_[offset + 1] << 8); }
    uint16_t dispcnt() const { return reg16(0); }
    uint16_t paletteColor(int index) const {
        return static_cast<uint16_t>(palette[static_cast<size_t>(index) * 2] | palette[static_cast<size_t>(index) * 2 + 1] << 8);
    }
    void textLine(int bg, int y);
    void affineLine(int bg);
    void bitmapLine(int mode, int bg);
    void spriteLine(int y);

    plum::VideoFrame* frame_ = nullptr;
    bool drawing_ = true;
    std::array<uint8_t, 0x58> io_{};
    // The rotated backgrounds' (BG2, BG3) reference point as it moves down the screen.
    int32_t refX_[2] = {}, refY_[2] = {};

    // One line of each layer: the colour (BGR555), with bit 15 set where it is empty.
    static constexpr uint16_t kClear = 0x8000;
    uint16_t bgLine_[4][kScreenWidth] = {};
    uint16_t objLine_[kScreenWidth] = {};
    uint8_t objPriority_[kScreenWidth] = {};
    bool objSemi_[kScreenWidth] = {};
    bool objWindow_[kScreenWidth] = {};
    uint8_t objNumber_[kScreenWidth] = {};
};

}  // namespace plumnin::gba
