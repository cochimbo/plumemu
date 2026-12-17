#pragma once

#include <array>
#include <cstdint>

#include "core/state_io.h"
#include "core/video_frame.h"
#include "gb_look.h"
#include "gb_sgb.h"

namespace plumnin::gb {

constexpr int kScreenWidth = 160, kScreenHeight = 144;
constexpr int kDotsPerLine = 456, kLines = 154;
constexpr int kDotsPerFrame = kDotsPerLine * kLines;  // 70224

// The picture processor: modes and their interrupts dot by dot, and mode 3 as the real
// one draws it, a pixel a dot out of a FIFO that a fetcher fills (the background or the
// window, 8 pixels at a time, and the sprites over them), so a register written halfway
// through a line changes the pixels after it and mode 3 lasts what the fetches take.
// The background, the window and the sprites are kept apart for the 3D view.
class Ppu {
public:
    enum Interrupt : uint8_t { VBlank = 1, Stat = 2 };

    void reset(bool color);
    // `dots` of the 4194304 Hz clock; the interrupts it raises are or'ed into `irq`.
    void run(int dots, uint8_t& irq);
    uint8_t read(uint16_t address) const;
    void write(uint16_t address, uint8_t value, uint8_t& irq);

    void setFrame(VideoFrame* frame) { frame_ = frame; }
    void setDrawing(bool on) { drawing_ = on; }
    void setDoubleSpeed(bool on) { doubleSpeed_ = on; }
    // The OAM byte an OAM DMA writes next (0 when there is none).
    void setDmaIndex(int index) { dmaIndex_ = index; }
    bool drawing() const { return drawing_; }
    // The four shades of a Game Boy game, 0xFFRRGGBB, lightest first.
    void setDmgPalette(const std::array<uint32_t, 4>& colours) { look_.all(colours); }
    // The same, a set for the background and one for each of the sprites' palettes (the Color's
    // boot ROM gives an old game three).
    void setLook(const Look& look) { look_ = look; }
    // On the Super Game Boy the shades are coloured by it (nullptr: not on one), and the picture
    // is drawn from (x, y) of the frame, with its border around.
    void setSgb(Sgb* sgb, int x, int y) {
        sgb_ = sgb;
        originX_ = x;
        originY_ = y;
    }
    // The shades (0-3) of the last picture drawn, 160x144, when on the Super Game Boy.
    const uint8_t* shades() const { return shades_; }

    // A frame ended (the vertical blank started, or 70224 dots went by with the LCD off).
    bool takeFrameDone() {
        const bool d = frameDone_;
        frameDone_ = false;
        return d;
    }
    // A horizontal blank started: the Color's HBlank DMA copies 16 bytes.
    bool takeHblank() {
        const bool h = hblank_;
        hblank_ = false;
        return h;
    }
    bool lcdOn() const { return lcdc_ & 0x80; }
    // What the processor cannot reach while the picture is being drawn: OAM in modes 2
    // and 3, VRAM and the Color's palettes in mode 3.
    bool oamBlocked() const { return (lcdc_ & 0x80) && (mode_ == 3 || (mode_ == 2 && !firstLine_)); }
    bool vramBlocked() const {
        return (lcdc_ & 0x80) && (mode_ == 3 || (mode_ == 2 && dot_ >= 80 && !firstLine_));
    }
    // Writes get through for a little longer: OAM in a line's first cycle and between
    // modes 2 and 3, VRAM until mode 3 really starts.
    bool oamWriteBlocked() const {
        return (lcdc_ & 0x80) && (mode_ == 3 || (mode_ == 2 && !firstLine_ && dot_ >= 4 && dot_ < 80));
    }
    bool palBlocked() const;
    bool vramWriteBlocked() const { return (lcdc_ & 0x80) && mode_ == 3; }
    bool color() const { return color_; }
    // The Color's background palettes (8 of 4 colours, 2 bytes each), for the level readers.
    const uint8_t* bgPalettes() const { return bgPal_; }
    // The background's colour `index` (0-3) as the original Game Boy shows it now (BGP).
    uint32_t dmgBgColour(int index) const { return look_.bg[static_cast<size_t>((bgp_ >> (index * 2)) & 3)]; }

    uint8_t vram[2][0x2000] = {};
    uint8_t oam[0xA0] = {};
    uint8_t vramBank = 0;

    template <class Ar>
    void state(Ar& ar) {
        ar(vram[0], vram[1], oam, vramBank, lcdc_, stat_, scy_, scx_, ly_, lyc_, bgp_, obp_, wy_, wx_, line_, dot_,
           mode_, mode3End_, statLine_, lycFlag_, lineStart_, wyHit_, firstLine_, offDots_, frameDone_, hblank_, bcps_, ocps_,
           bgPal_, obPal_, opri_, unwrappedScx_);
        ar(m3_.phase, m3_.pos, m3_.lcdX, m3_.fetchState, m3_.tileIndexAddr, m3_.tileDataAddr, m3_.curTile, m3_.curAttr,
           m3_.tileData, m3_.wxTriggered, m3_.windowTileX, m3_.windowY, m3_.windowFetching, m3_.insertBgPixel,
           m3_.fractional, m3_.duringObjFetch, m3_.bgHead, m3_.bgSize, m3_.bgIndex, m3_.bgAttr, m3_.bgSource, m3_.objHead,
           m3_.objSize, m3_.objIndex, m3_.objAttr, m3_.objPrio, m3_.objOam, m3_.objX, m3_.objY, m3_.objTile, m3_.objFlags,
           m3_.objData, m3_.sprites, m3_.spriteCount, lastColour_, m0Early_, m0At_, shift_);
        if constexpr (Ar::kLoading) cacheColours();
    }

private:
    void setMode(int mode, uint8_t& irq);
    void updateStat(uint8_t& irq);
    void scanSprite(int n);  // mode 2 looks at one OAM entry each 2 dots
    struct M3;
    void startMode3();
    bool mode3Dot(M3& m);  // one dot of mode 3; true on its last
    int mode3Left() const;
    int mode3Shift() const;  // the dots mode 3 has left, if the registers stay as they are
    bool windowCheck(M3& m);
    bool objectMatch(const M3& m) const;
    static uint8_t objectX(const M3& m);
    void advanceFetcher(M3& m);
    void renderPixel(M3& m);
    void finishLine();
    void outputPixel(uint8_t bgIndex, uint8_t bgAttr, uint16_t bgSource, int objSlot, bool bgPriority);
    void blankFrame();
    // The Color's palettes as 0xFFRRGGBB, kept up to date as they are written.
    void cacheColour(bool objects, int index);
    void cacheColours();
    uint32_t bgRgb(int palette, int index) const { return bgRgb_[palette * 4 + index]; }
    uint32_t obRgb(int palette, int index) const { return obRgb_[palette * 4 + index]; }
    uint32_t bgRgb_[32] = {}, obRgb_[32] = {};

    bool color_ = false;
    VideoFrame* frame_ = nullptr;
    bool drawing_ = true;
    Look look_{{0xFFE0F8D0u, 0xFF88C070u, 0xFF346856u, 0xFF081820u},
               {0xFFE0F8D0u, 0xFF88C070u, 0xFF346856u, 0xFF081820u},
               {0xFFE0F8D0u, 0xFF88C070u, 0xFF346856u, 0xFF081820u}};
    Sgb* sgb_ = nullptr;
    int originX_ = 0, originY_ = 0;
    uint8_t shades_[kScreenWidth * kScreenHeight] = {};

    uint8_t lcdc_ = 0x91, stat_ = 0, scy_ = 0, scx_ = 0, ly_ = 0, lyc_ = 0, bgp_ = 0xFC;
    uint8_t obp_[2] = {0xFF, 0xFF};
    uint8_t wy_ = 0, wx_ = 0;
    int line_ = 0, dot_ = 0, mode_ = 0, mode3End_ = 252;
    bool statLine_ = false;
    bool lycFlag_ = false;
    bool lineStart_ = false;  // the first cycle of a line
    bool wyHit_ = false;
    bool firstLine_ = false;  // the line after the LCD is switched on has no mode 2
    int offDots_ = 0;
    bool frameDone_ = false, hblank_ = false;
    uint8_t bcps_ = 0, ocps_ = 0;
    uint8_t bgPal_[64] = {}, obPal_[64] = {};
    uint8_t opri_ = 0;
    int32_t unwrappedScx_ = 0;  // SCX that keeps counting past 255, for the 3D camera
    // Mode 3, dot by dot: all it keeps, so it can also be run ahead on a copy.
    enum Phase : uint8_t { Idle, Loop, AfterWindow, ObjWait, ObjB, ObjB2, ObjC, ObjC2, ObjD, AfterObj };
    enum Fetch : uint8_t { TileT1, TileT2, LowT1, LowT2, HighT1, HighT2, Push };
    struct M3 {
        uint8_t phase = Idle;
        uint8_t pos = 0;  // the pixel being drawn: -16 to -1 (as 240-255) while scrolling, then 0-159
        uint8_t lcdX = 0;  // where the next pixel goes on the screen
        uint8_t fetchState = TileT1;
        uint16_t tileIndexAddr = 0, tileDataAddr = 0;
        uint8_t curTile = 0, curAttr = 0;
        uint8_t tileData[2] = {};
        bool wxTriggered = false;  // the fetcher is on the window
        uint8_t windowTileX = 0, windowY = 0xFF;  // the window's line, counted as it starts on each
        bool windowFetching = false, insertBgPixel = false, fractional = false, duringObjFetch = false;
        // The background FIFO (8 pixels: colour index; palette, priority and window bits;
        // tile) and the sprites' one beside it (colour index; palette and behind bits;
        // priority; OAM entry).
        uint8_t bgHead = 0, bgSize = 0;
        uint8_t bgIndex[8] = {}, bgAttr[8] = {};
        uint16_t bgSource[8] = {};
        uint8_t objHead = 0, objSize = 0;
        uint8_t objIndex[8] = {}, objAttr[8] = {}, objPrio[8] = {}, objOam[8] = {};
        // The line's sprites (the first ten in OAM that cover it) as the fetcher takes
        // them: the last one first, the one most to the left; their X and Y as OAM had them.
        uint8_t sprites[10] = {}, objX[10] = {}, objY[10] = {};
        uint8_t spriteCount = 0;
        uint8_t objTile = 0, objFlags = 0;
        uint8_t objData[2] = {};
    };
    M3 m3_;
    bool m0Early_ = false;  // the horizontal blank's interrupt went off before mode 3's last dot
    int m0At_ = -1;
    uint8_t shift_ = 4;  // mode3Shift() for this line  // the dot it is due, while mode 3 ends with no register written
    uint32_t lastColour_ = 0;
    bool doubleSpeed_ = false;
    int dmaIndex_ = 0;
};

}  // namespace plumnin::gb
