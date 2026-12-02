// The VIP, the Virtual Boy's picture processor: 256 KB of its own memory with the frame
// buffers of each eye (two of each, 384 x 224 at 2 bits a dot), the 2048 characters, the
// background maps, the 32 worlds and the 1024 objects. Each game frame it draws the worlds
// into the frame buffers that are not being shown, 8 lines at a time; each frame of the
// display (50 a second) it shows the left eye's buffer and then the right one's, with the
// brightness of its registers. plumemu shows both eyes at once in red and cyan (anaglyph),
// or one of them in red, as the console's screens are.
#pragma once

#include <cstdint>
#include <vector>

#include "core/video_frame.h"

namespace plumvb {

// How plumemu shows the two eyes.
enum class Stereo : uint8_t {
    Anaglyph = 0,  // the left eye in red, the right one in cyan (glasses red-cyan)
    LeftEye = 1,   // only the left eye, red
    RightEye = 2,  // only the right eye, red
};

class Vip {
public:
    static constexpr int kWidth = 384, kHeight = 224;
    static constexpr uint32_t kVramSize = 0x40000;
    // A display frame: 20 ms of the 20 MHz processor.
    static constexpr int kFrameCycles = 400000;

    // The interrupts (INTPND, INTENB, INTCLR).
    static constexpr uint16_t kScanErr = 0x0001, kLfbEnd = 0x0002, kRfbEnd = 0x0004, kGameStart = 0x0008,
                              kFrameStart = 0x0010, kSbHit = 0x2000, kXpEnd = 0x4000, kTimeErr = 0x8000;

    void reset();
    uint8_t read8(uint32_t address);
    uint16_t read16(uint32_t address);
    void write8(uint32_t address, uint8_t value);
    void write16(uint32_t address, uint16_t value);

    // Runs the VIP by that many cycles of the processor, inside the display frame.
    void run(int cycles);
    // The display frame reached its end (run() does nothing past it): newFrame() starts the next.
    bool frameDone() const;
    void newFrame();
    // Whether it asks for its interrupt (level 4).
    bool irq() const { return (pending_ & enable_) != 0; }
    // Cycles until the next thing it does (for the processor's HALT), at most `limit`.
    int cyclesToEvent(int limit) const;
    int frameCycle() const { return cycle_; }

    // The picture of the frame shown last, in `stereo`'s colours.
    void output(plum::VideoFrame& f, Stereo stereo) const;
    // A dot of an eye's frame buffer as shown now (0-3), for the tests.
    int shownDot(int eye, int x, int y) const;
    // Draws the worlds of the whole picture now, into the buffers being drawn (the tests).
    void drawAll();

    uint8_t* vram() { return vram_.data(); }
    uint16_t vram16(uint32_t a) const {
        a &= kVramSize - 2;
        return static_cast<uint16_t>(vram_[a] | vram_[a + 1] << 8);
    }
    uint16_t reg(uint32_t offset) const;

    template <class Ar>
    void state(Ar& ar) {
        ar(vram_, pending_, enable_, dpctrl_, xpctrl_, brt_, rest_, frmcyc_, spt_, gplt_, jplt_, bkcol_, cycle_,
           frameCount_, drawBuf_, drawing_, drawRow_, displaying_, xpEnable_, overtime_);
    }

private:
    void startFrame();
    void drawRow(int row);
    void bgWorld(const uint16_t* h, int y0, int y1);
    void objWorld(int group, int y0, int y1);
    int bgDot(int px, int py, int scx, int scy, bool over, int mapBase, uint16_t overCell) const;
    int charDot(uint16_t cell, int cx, int cy) const;
    void put(int eye, int x, int y, int shade);
    uint32_t bufferBase(int eye, int buf) const { return static_cast<uint32_t>((eye ? 0x10000 : 0) + (buf ? 0x8000 : 0)); }
    void writeReg(uint32_t offset, uint16_t value);
    uint32_t charAddress(uint32_t a) const;

    std::vector<uint8_t> vram_ = std::vector<uint8_t>(kVramSize);
    uint16_t pending_ = 0, enable_ = 0;
    uint16_t dpctrl_ = 0, xpctrl_ = 0;
    uint8_t brt_[3] = {};
    uint16_t rest_ = 0;
    uint8_t frmcyc_ = 0;
    uint16_t spt_[4] = {};
    uint8_t gplt_[4] = {}, jplt_[4] = {};
    uint8_t bkcol_ = 0;
    int32_t cycle_ = 0;       // into the display frame
    int32_t frameCount_ = 0;  // display frames into the game frame
    uint8_t drawBuf_ = 0;     // the pair of buffers being drawn (the other one is shown)
    bool drawing_ = false;
    int32_t drawRow_ = 0;     // the next row of 8 lines to draw
    int32_t displaying_ = -1; // the eye being shown (0 left, 1 right), -1 none
    bool xpEnable_ = false;   // drawing on (XPEN), as of the game frame's start
    bool overtime_ = false;
};

}  // namespace plumvb
