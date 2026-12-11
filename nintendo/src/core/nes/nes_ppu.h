#pragma once

#include <algorithm>

#include <array>
#include <cstdint>

#include "core/state_io.h"
#include "core/video_frame.h"
#include "nes_cart.h"

namespace plumnin::nes {

constexpr int kDotsPerLine = 341;
// Of the 240 lines the PPU draws, a TV shows about 224: the frame leaves out the
// first and last 8.
constexpr int kFirstShownLine = 8, kShownLines = 224;

// The picture processor (2C02, 2C07 on PAL), one dot at a time: the background's
// shift registers, the sprite evaluation of the next line with its overflow bug, and
// the fetches the mappers watch on the address bus.
class Ppu {
public:
    Ppu();
    void setFrame(VideoFrame* f) { frame_ = f; }
    void setMapper(Mapper* m);
    void power(bool pal);
    void reset();
    void setDrawing(bool on) { drawing_ = on; }
    void setUnlimitedSprites(bool on) { unlimited_ = on; }

    void step();  // one dot
    uint8_t read(uint16_t reg);
    uint8_t peek(uint16_t reg) const;
    void write(uint16_t reg, uint8_t value);

    // The /NMI line: low (true here) while in vblank with NMIs on.
    bool nmi() const { return (status_ & 0x80) && (ctrl_ & 0x80); }
    bool takeFrameDone() {
        const bool d = frameDone_;
        frameDone_ = false;
        return d;
    }
    int scanline() const { return scanline_; }
    int dot() const { return dot_; }
    // For the level readers: the PPU's memory as it reads it (patterns through the mapper,
    // name tables, the palette at 0x3F00), a palette entry's colour and PPUCTRL.
    uint8_t memory(uint16_t address) const {
        return (address & 0x3FFF) >= 0x3F00 ? paletteRead(address) : busRead(static_cast<uint16_t>(address & 0x3FFF));
    }
    uint32_t colour(uint8_t entry) const { return rgb_[entry & 0x3F]; }
    uint8_t control() const { return ctrl_; }

    // The Zapper's photodiode: the dot and PPU line it points at (-1, -1: none). It sees
    // light while the beam is a few lines past a bright pixel there; the CRT's phosphor
    // and the Zapper's circuit keep the light for about 25 lines.
    void setLightSensor(int x, int line) {
        if (x != sensorX_ || line != sensorLine_) clearLightSensor();
        sensorX_ = x;
        sensorLine_ = line;
    }
    bool lightSensed() const;
    // What the sensor saw is not part of a savestate: forgotten when one is loaded.
    void clearLightSensor() {
        sensorFrame_.fill(0xFFFFFFFFu);
        sensorBright_.fill(false);
    }

    std::array<uint8_t, 0x1000> vram{};  // nametables (2 KB, or 4 KB with four-screen VRAM)
    std::array<uint8_t, 0x100> oam{};
    std::array<uint8_t, 0x20> palette{};

    template <class Ar>
    void state(Ar& ar) {
        ar(vram, oam, palette, secondary_, ctrl_, mask_, status_, oamAddr_, v_, t_, x_, w_, buffer_, openBus_,
           openBusFrame_, scanline_, dot_, odd_, frames_, dots_, skipDot_, ignoreRead_, preventVbl_, pendingV_, pendingDelay_);
        ar(ntByte_, atByte_, loByte_, hiByte_, bgLo_, bgHi_, atLo_, atHi_);
        ar(copyBuffer_, secAddr_, spriteH_, spriteL_, inRange_, copyDone_, sprite0Added_, sprite0Line_, overflowCount_,
           foundSprites_, lineSprites_, spX_, spAttr_, spLo_, spHi_, spIndex_, secIndex_);
        // The sprite counters as rendering leaves them (F-blank tricks aside).
        const int done = scanline_ < 240 && dot_ >= 1 && dot_ <= 256 ? dot_ - 1 : 0;
        for (size_t i = 0; i < spX_.size(); ++i) {
            spCnt_[i] = static_cast<uint8_t>(std::max(0, spX_[i] - done));
            spShift_[i] = static_cast<uint8_t>(std::clamp(done - spX_[i], 0, 8));
        }
    }

private:
    bool rendering() const { return mask_ & 0x18; }
    uint8_t fetch(uint16_t address);
    void bufferRead();
    uint8_t oamCorruptionRow(int dot) const;
    static constexpr uint8_t kReadDelay = 5;
    uint8_t busRead(uint16_t address) const;
    uint8_t spriteRead(uint16_t address) const;
    void busWrite(uint16_t address, uint8_t value);
    void setBusAddress(uint16_t address);
    uint8_t paletteRead(uint16_t address) const;
    void incX();
    void incY();
    void incrementV();
    void backgroundDot();
    void evaluateDot();
    void clockSprites(bool shift);
    void spriteFetch();
    void extraSprites();
    void pixel();
    void blankPixel();
    void output(int x, int bgIdx, int bgPal, uint16_t bgTile, int spIdx, int spPal, int slot);
    uint8_t decayedOpenBus(uint8_t mask);
    void driveOpenBus(uint8_t value, uint8_t mask);

    VideoFrame* frame_ = nullptr;
    Mapper* mapper_ = nullptr;
    bool ownBus_ = false;  // the mapper takes every access to the PPU's bus (MMC5)
    bool pal_ = false, drawing_ = true, unlimited_ = false;
    int lastLine_ = 261;  // the pre-render line

    std::array<uint8_t, 0x20> secondary_{};
    uint8_t ctrl_ = 0, mask_ = 0, status_ = 0, oamAddr_ = 0;
    uint16_t v_ = 0, t_ = 0;
    uint8_t x_ = 0;
    bool w_ = false;
    uint8_t buffer_ = 0, openBus_ = 0;
    std::array<uint32_t, 8> openBusFrame_{};  // when each bit of the open bus was last driven
    int16_t scanline_ = 0, dot_ = 0;
    bool odd_ = false, frameDone_ = false, preventVbl_ = false;
    uint32_t frames_ = 0;
    uint64_t dots_ = 0;
    bool skipDot_ = false;
    uint8_t ignoreRead_ = 0;  // dots during which a 2007 read is ignored
    uint16_t pendingV_ = 0;
    uint8_t pendingDelay_ = 0;  // a 2006 write reaches v a few dots later

    // Background fetches and shifters.
    uint8_t ntByte_ = 0, atByte_ = 0, loByte_ = 0, hiByte_ = 0;
    uint16_t bgLo_ = 0, bgHi_ = 0, atLo_ = 0, atHi_ = 0;
    // The tile (and its pattern table) of each bit of bgLo_, bit 15 first: only for the
    // frame's per-pixel info, so not part of a savestate.
    std::array<uint16_t, 16> bgTile_{};

    // Sprite evaluation (for the next line) and the sprites of this line.
    uint8_t copyBuffer_ = 0, secAddr_ = 0, spriteH_ = 0, spriteL_ = 0;
    bool inRange_ = false, copyDone_ = false, sprite0Added_ = false, sprite0Line_ = false;
    bool firstSprite_ = false;
    uint8_t oam2Reset_ = 0;  // dots until the secondary OAM address is cleared
    uint8_t fetchY_ = 0xFF, fetchTile_ = 0xFF, fetchAttr_ = 0xFF, fetchX_ = 0xFF;  // the sprite being fetched  // evaluation is still on the sprite it started with
    uint8_t pendingMask_ = 0, maskDelay_ = 0;  // a 2001 write on its way
    // A 2007 read fills the read buffer a few dots after the processor's read ends (the
    // PPU's data state machine). While rendering, the buffer gets whatever the fetch on
    // that dot reads; on a dot where the fetch sets up its address (ALE) the two clash.
    uint8_t readDelay_ = 0;
    uint16_t readAddress_ = 0;
    bool aleClash_ = false, readBump_ = false;
    uint8_t lastFetch_ = 0;    // the data of the PPU's last read on its bus
    uint16_t preResetV_ = 0;   // v before dot 257's horizontal reset
    bool oamCorrupt_ = false;  // rendering was turned off mid-line: OAM row corruptRow_ awaits
    uint8_t corruptRow_ = 0;
    uint8_t overflowCount_ = 0;
    uint8_t foundSprites_ = 0;  // found by this line's evaluation
    uint8_t lineSprites_ = 0;   // drawn on this line (more than 8 with unlimited sprites)
    std::array<uint8_t, 64> spX_{}, spAttr_{}, spLo_{}, spHi_{};
    std::array<uint8_t, 64> spCnt_{}, spShift_{};  // each sprite's X counter and the bits it has put out
    std::array<uint8_t, 64> spIndex_{};
    std::array<uint8_t, 8> secIndex_{};  // the OAM number of each sprite in secondary OAM

    std::array<uint32_t, 512> rgb_{};

    // The Zapper: where it points, and for each of the 5 lines around it the frame when
    // the beam last went by and whether it was bright there.
    void sense(int x, uint8_t colour);
    int sensorX_ = -1, sensorLine_ = -1;
    std::array<uint32_t, 5> sensorFrame_{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    std::array<bool, 5> sensorBright_{};
};

}  // namespace plumnin::nes
