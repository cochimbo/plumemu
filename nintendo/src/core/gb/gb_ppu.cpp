#include "gb_ppu.h"

#include <algorithm>
#include <cstring>

namespace plumnin::gb {

void Ppu::reset(bool color) {
    M3& m = m3_;
    color_ = color;
    std::memset(vram, 0, sizeof vram);
    std::memset(oam, 0, sizeof oam);
    vramBank = 0;
    lcdc_ = 0x91;
    stat_ = 0;
    scy_ = scx_ = 0;
    lyc_ = 0;
    bgp_ = 0xFC;
    obp_[0] = obp_[1] = 0xFF;
    wy_ = wx_ = 0;
    // Where the boot ROM leaves it: the first frame's vertical blank about to end.
    line_ = 0;
    ly_ = 0;
    dot_ = 0;
    mode_ = 2;
    mode3End_ = 252;
    statLine_ = false;
    lycFlag_ = true;
    lineStart_ = false;
    wyHit_ = false;
    m.windowY = 0xFF;
    m.wxTriggered = false;
    m.phase = Idle;
    m.spriteCount = 0;
    firstLine_ = false;
    offDots_ = 0;
    frameDone_ = hblank_ = false;
    bcps_ = ocps_ = 0;
    // The Color's palettes start white.
    std::memset(bgPal_, 0xFF, sizeof bgPal_);
    std::memset(obPal_, 0xFF, sizeof obPal_);
    cacheColours();
    opri_ = color ? 0 : 1;
    unwrappedScx_ = 0;
    m.spriteCount = 0;
}

void Ppu::cacheColour(bool objects, int i) {
    const uint8_t* pal = objects ? obPal_ : bgPal_;
    const int c = pal[i * 2] | pal[i * 2 + 1] << 8;
    auto ch = [](int v) { return static_cast<uint32_t>(v << 3 | v >> 2); };
    (objects ? obRgb_ : bgRgb_)[i] = 0xFF000000u | ch(c & 31) << 16 | ch((c >> 5) & 31) << 8 | ch((c >> 10) & 31);
}

void Ppu::cacheColours() {
    for (int i = 0; i < 32; ++i) {
        cacheColour(false, i);
        cacheColour(true, i);
    }
}

bool Ppu::palBlocked() const {
    // From 3 dots into mode 3 to a little after it ends (8 dots, 5 at the fast speed).
    if (!(lcdc_ & 0x80) || line_ >= kScreenHeight || firstLine_ || dot_ < 87) return false;
    return mode3End_ == kDotsPerLine || dot_ <= mode3End_ + (doubleSpeed_ ? 5 : 8);
}

void Ppu::updateStat(uint8_t& irq) {
    // The LY=LYC comparison only runs with the LCD on; off, its result stays as it was.
    if (lcdc_ & 0x80) lycFlag_ = ly_ == lyc_;
    const bool line = ((stat_ & 0x40) && lycFlag_) || ((stat_ & 0x08) && mode_ == 0) ||
                      ((stat_ & 0x10) && mode_ == 1) || ((stat_ & 0x20) && mode_ == 2);
    if (line && !statLine_) irq |= Stat;
    statLine_ = line;
}

void Ppu::setMode(int mode, uint8_t& irq) {
    mode_ = mode;
    updateStat(irq);
}

void Ppu::scanSprite(int n) {
    // The sprites on this line: the first ten in OAM that cover it, kept with the one
    // most to the left last (the first in OAM of those at the same X), the one the
    // fetcher takes first.
    M3& m = m3_;
    if (m.spriteCount == 10) return;
    const int height = lcdc_ & 4 ? 16 : 8;
    // During an OAM DMA the scan reads what the DMA is writing.
    const int at = dmaIndex_ > 0 && dmaIndex_ < 0xA0 && !doubleSpeed_ ? dmaIndex_ & ~1 : n * 4;
    const uint8_t y = oam[at], x = oam[at + 1];
    const int top = y - 16;
    if (line_ < top || line_ >= top + height) return;
    int j = 0;
    while (j < m.spriteCount && m.objX[j] > x) ++j;
    for (int k = m.spriteCount; k > j; --k) {
        m.sprites[k] = m.sprites[k - 1];
        m.objX[k] = m.objX[k - 1];
        m.objY[k] = m.objY[k - 1];
    }
    m.sprites[j] = static_cast<uint8_t>(n);
    m.objX[j] = x;
    m.objY[j] = y;
    ++m.spriteCount;
}

// Mode 3's fetcher and FIFOs follow the model of SameBoy's display.c (Copyright (c)
// 2015-2025 Lior Halphon, Expat/MIT license): the fetch steps, the 8 pixels thrown away
// at the start, the window and sprite timings and their quirks.
void Ppu::startMode3() {
    M3& m = m3_;
    // The FIFO starts with 8 pixels that are thrown away, while the first tile is fetched.
    m.bgHead = 0;
    m.bgSize = 8;
    std::memset(m.bgIndex, 0, sizeof m.bgIndex);
    std::memset(m.bgAttr, 0, sizeof m.bgAttr);
    std::memset(m.bgSource, 0, sizeof m.bgSource);
    m.objHead = m.objSize = 0;
    m.pos = 0xF0;  // -16
    m.lcdX = 0;
    m.fractional = false;
    m.fetchState = TileT1;
    m.windowFetching = m.insertBgPixel = m.duringObjFetch = false;
    if (firstLine_) m.wxTriggered = false;
    m.phase = Loop;
}

// What X a sprite must have to be fetched now: the one 8 pixels on, 0 all through the
// scrolling at the start.
uint8_t Ppu::objectX(const M3& m) {
    const uint8_t x = static_cast<uint8_t>(m.pos + 8);
    return x > 0xF0 ? 0 : x;
}

bool Ppu::objectMatch(const M3& m) const {
    // With sprites off the Game Boy skips them, the Color only hides their pixels.
    return m.spriteCount && ((lcdc_ & 2) || color_) && m.objX[m.spriteCount - 1] == objectX(m);
}

// Whether the window starts here; false if that costs this dot.
bool Ppu::windowCheck(M3& m) {
    if (!m.wxTriggered && wyHit_ && (lcdc_ & 0x20)) {
        bool start = false;
        if (wx_ == 0) {
            start = m.pos == 0xF9 || (m.pos == 0xF0 && (scx_ & 7)) || (m.pos >= 0xF1 && m.pos <= 0xF8);
        } else if (wx_ < 166 + (color_ ? 1 : 0)) {
            if (wx_ == static_cast<uint8_t>(m.pos + 7)) {
                start = true;
            } else if (!color_ && wx_ == static_cast<uint8_t>(m.pos + 6)) {
                // The Game Boy also takes it a pixel early, and its screen falls a pixel behind.
                start = true;
                if (m.lcdX > 0) --m.lcdX;
            }
        }
        if (start) {
            ++m.windowY;
            m.windowTileX = 0;
            m.bgSize = 0;
            m.wxTriggered = true;
            m.fetchState = TileT1;
            m.windowFetching = true;
            if (wx_ == 0 && (scx_ & 7) && !color_) return false;  // a dot more
        } else if (!color_ && wx_ == 166 && wx_ == static_cast<uint8_t>(m.pos + 7)) {
            ++m.windowY;
        }
    }
    return true;
}

void Ppu::advanceFetcher(M3& m) {
    switch (m.fetchState) {
        case TileT1: {
            if (!(lcdc_ & 0x20)) m.wxTriggered = false;
            const int map = m.wxTriggered ? (lcdc_ & 0x40 ? 0x1C00 : 0x1800) : (lcdc_ & 8 ? 0x1C00 : 0x1800);
            const uint8_t y = m.wxTriggered ? m.windowY : static_cast<uint8_t>(line_ + scy_);
            int x;
            if (m.wxTriggered) x = m.windowTileX;
            else if (static_cast<uint8_t>(m.pos + 16) < 8) x = scx_ >> 3;
            else x = ((scx_ + m.pos + 8 - (color_ && !m.duringObjFetch ? 1 : 0)) / 8) & 31;
            m.tileIndexAddr = static_cast<uint16_t>(map + x + y / 8 * 32);
            m.fetchState = TileT2;
            return;
        }
        case TileT2:
            m.curTile = vram[0][m.tileIndexAddr];
            m.curAttr = color_ ? vram[1][m.tileIndexAddr] : 0;
            m.fetchState = LowT1;
            return;
        case LowT1:
        case HighT1: {
            const uint8_t y = m.wxTriggered ? m.windowY : static_cast<uint8_t>(line_ + scy_);
            int address = lcdc_ & 0x10 ? m.curTile * 16 : 0x1000 + static_cast<int8_t>(m.curTile) * 16;
            if (m.curAttr & 8) address += 0x2000;
            const int row = (y & 7) ^ (m.curAttr & 0x40 ? 7 : 0);
            m.tileDataAddr = static_cast<uint16_t>(address + row * 2 + (m.fetchState == HighT1 ? 1 : 0));
            ++m.fetchState;
            return;
        }
        case LowT2:
            m.tileData[0] = vram[m.tileDataAddr >> 13][m.tileDataAddr & 0x1FFF];
            m.fetchState = HighT1;
            return;
        case HighT2:
            m.tileData[1] = vram[m.tileDataAddr >> 13][m.tileDataAddr & 0x1FFF];
            if (m.wxTriggered) m.windowTileX = (m.windowTileX + 1) & 31;
            m.fetchState = Push;
            [[fallthrough]];
        default: {
            if (m.bgSize) return;
            if (wyHit_ && !(lcdc_ & 0x20) && !color_) {
                // The Game Boy puts a pixel in where the window would have started, if it
                // was turned off.
                uint8_t at = static_cast<uint8_t>(m.pos + 7);
                if (at > 167) at = 0;
                if (wx_ == at) {
                    m.bgHead = (m.bgHead - 1) & 7;
                    m.bgIndex[m.bgHead] = m.bgAttr[m.bgHead] = 0;
                    m.bgSource[m.bgHead] = 0;
                    m.bgSize = 1;
                    return;
                }
            }
            const bool flip = m.curAttr & 0x20;
            const uint8_t attr = static_cast<uint8_t>((m.curAttr & 0x87) | (m.wxTriggered ? 0x40 : 0));
            const uint16_t source = static_cast<uint16_t>(
                (lcdc_ & 0x10 ? m.curTile : 0x100 + static_cast<int8_t>(m.curTile)) | (m.curAttr & 8) << 6);
            for (int i = 0; i < 8; ++i) {
                const int bit = flip ? i : 7 - i;
                const int slot = (m.bgHead + i) & 7;
                m.bgIndex[slot] = static_cast<uint8_t>(((m.tileData[0] >> bit) & 1) | ((m.tileData[1] >> bit) & 1) << 1);
                m.bgAttr[slot] = attr;
                m.bgSource[slot] = source;
            }
            m.bgSize = 8;
            m.fetchState = TileT1;
            return;
        }
    }
}

void Ppu::renderPixel(M3& m) {
    // Nothing comes out while a sprite at X 0 is waiting.
    if (m.spriteCount && ((lcdc_ & 2) || color_) && m.objX[m.spriteCount - 1] == 0) return;
    if (!m.bgSize) return;
    uint8_t index = 0, attr = 0;
    uint16_t source = 0;
    if (m.insertBgPixel) {
        m.insertBgPixel = false;
    } else {
        index = m.bgIndex[m.bgHead];
        attr = m.bgAttr[m.bgHead];
        source = m.bgSource[m.bgHead];
        m.bgHead = (m.bgHead + 1) & 7;
        --m.bgSize;
    }
    bool priority = attr & 0x80;
    int objSlot = -1;
    if (m.objSize) {
        const int slot = m.objHead;
        m.objHead = (m.objHead + 1) & 7;
        --m.objSize;
        if (m.objIndex[slot] && (lcdc_ & 2)) {
            objSlot = slot;
            if (m.objAttr[slot] & 0x80) priority = true;
        }
    }
    // The scrolling: pixels go to waste until the position reaches SCX's fine part.
    if (static_cast<uint8_t>(m.pos + 16) < 8) {
        if (m.pos == 0xEF) {
            m.pos = 0xF0;
        } else if ((m.pos & 7) == (scx_ & 7)) {
            m.pos = 0xF8;
        } else if (m.windowFetching && (m.pos & 7) == 6 && (scx_ & 7) == 7) {
            m.pos = 0xF8;
        } else if (m.pos == 0xF7) {
            m.pos = 0xF0;
            return;
        } else {
            m.fractional = true;
        }
    }
    m.windowFetching = false;
    if (m.pos >= 160) {
        ++m.pos;
        return;
    }
    if (&m == &m3_ && drawing_ && frame_ && m.lcdX < kScreenWidth) outputPixel(index, attr, source, objSlot, priority);
    ++m.pos;
    ++m.lcdX;
}

void Ppu::outputPixel(uint8_t bgIndex, uint8_t bgAttr, uint16_t bgSource, int objSlot, bool bgPriority) {
    VideoFrame& f = *frame_;
    const M3& m = m3_;
    const int px = m.lcdX;
    const size_t i = static_cast<size_t>(line_ + originY_) * VideoFrame::kMaxWidth + static_cast<size_t>(px + originX_);
    // An original Game Boy's colours: the Super Game Boy gives each shade the colour of its 8x8 area.
    auto mono = [&](const std::array<uint32_t, 4>& set, int shade) {
        return sgb_ ? sgb_->colour(px, line_, shade) : set[static_cast<size_t>(shade)];
    };
    const bool bgOn = color_ || (lcdc_ & 1);
    if (!bgOn) bgIndex = 0;
    // Sprites always go over the background when the Color's LCDC bit 0 is off.
    if (color_ && !(lcdc_ & 1)) bgPriority = false;
    const int bgPalette = bgAttr & 7;
    const int bgShade = bgOn ? (bgp_ >> (bgIndex * 2)) & 3 : 0;
    const uint32_t bc = color_ ? bgRgb(bgPalette, bgIndex) : mono(look_.bg, bgShade);
    auto backdrop = [&] { return color_ ? bgRgb(0, 0) : mono(look_.bg, bgOn ? bgp_ & 3 : 0); };
    int topShade = bgShade;
    const Pixel bgPixel{static_cast<uint8_t>(bgPalette * 16 + bgIndex), (bgAttr & 0x40) ? Layer::Window : Layer::Back,
                        static_cast<bool>(bgAttr & 0x80), Shade::Normal, bgSource};
    uint32_t topColour = bc;
    Pixel topPixel;
    if (bgAttr & 0x40) {
        f.planeA[i] = bc;
        f.planeAInfo[i] = bgPixel;
        topPixel = bgPixel;
        // The background under the window, for the 3D view: what it would have shown.
        const int x = m.lcdX + scx_, yy = line_ + scy_;
        const int m = (lcdc_ & 8 ? 0x1C00 : 0x1800) + ((yy >> 3) & 31) * 32 + ((x >> 3) & 31);
        const uint8_t tile = vram[0][m], a = color_ ? vram[1][m] : 0;
        const int address = (lcdc_ & 0x10) ? tile * 16 : 0x1000 + static_cast<int8_t>(tile) * 16;
        const int row = (a & 0x40) ? 7 - (yy & 7) : yy & 7, col = (a & 0x20) ? 7 - (x & 7) : x & 7;
        const uint8_t* bank = vram[(a >> 3) & 1];
        const int bit = 7 - col;
        int index = ((bank[address + row * 2] >> bit) & 1) | ((bank[address + row * 2 + 1] >> bit) & 1) << 1;
        if (!bgOn) index = 0;
        const uint32_t c = color_ ? bgRgb(a & 7, index) : mono(look_.bg, bgOn ? (bgp_ >> (index * 2)) & 3 : 0);
        f.planeB[i] = index == 0 && c == backdrop() ? 0 : c;
        f.planeBInfo[i] = {static_cast<uint8_t>((a & 7) * 16 + index), Layer::Back, static_cast<bool>(a & 0x80),
                           Shade::Normal, static_cast<uint16_t>(address / 16 | (a & 8) << 6)};
    } else {
        const bool clear = bgIndex == 0 && bc == backdrop();
        f.planeB[i] = clear ? 0 : bc;
        f.planeBInfo[i] = bgPixel;
        f.planeA[i] = 0;
        f.planeAInfo[i] = Pixel{};
        topPixel = clear ? Pixel{} : bgPixel;
    }
    if (objSlot >= 0) {
        const int index = m.objIndex[objSlot], palette = m.objAttr[objSlot] & 7;
        const int shade = (obp_[palette & 1] >> (index * 2)) & 3;
        const uint32_t sc = color_ ? obRgb(palette, index) : mono(palette & 1 ? look_.obj1 : look_.obj0, shade);
        const bool behind = m.objAttr[objSlot] & 0x80;
        f.sprites[i] = sc;
        f.spriteInfo[i] = {static_cast<uint8_t>((8 + palette) * 16 + index), Layer::Sprite, !behind, Shade::Normal,
                           m.objOam[objSlot]};
        if (!(bgIndex && bgPriority)) {
            topShade = shade;
            topColour = sc;
            topPixel = f.spriteInfo[i];
        }
    } else {
        f.sprites[i] = 0;
        f.spriteInfo[i] = Pixel{};
    }
    f.rgba[i] = topColour;
    f.info[i] = topPixel;
    if (sgb_) shades_[line_ * kScreenWidth + px] = static_cast<uint8_t>(topShade);
    lastColour_ = topColour;
}

bool Ppu::mode3Dot(M3& m) {
    switch (m.phase) {
        case Loop:
            if (!windowCheck(m)) {
                m.phase = AfterWindow;
                return false;
            }
            [[fallthrough]];
        case AfterWindow:
            if (wx_ == static_cast<uint8_t>(m.pos + 7) && (!color_ || wx_ == 0) && m.wxTriggered && !m.windowFetching &&
                m.fetchState == TileT1 && m.bgSize == 8)
                m.insertBgPixel = true;
            // Sprites already passed (behind the scrolling) are never fetched.
            while (m.spriteCount && m.objX[m.spriteCount - 1] < objectX(m)) --m.spriteCount;
            m.duringObjFetch = true;
            if (objectMatch(m)) goto objWait;
            break;
        case AfterObj:
            if (objectMatch(m)) goto objWait;
            break;
        case ObjWait:
        objWait:
            // The sprite waits for the background fetch to finish and the FIFO to have pixels.
            m.phase = m.fetchState < HighT2 || !m.bgSize ? ObjWait : ObjB;
            advanceFetcher(m);
            return false;
        case ObjB: {
            advanceFetcher(m);
            const uint8_t* o = &oam[m.sprites[m.spriteCount - 1] * 4];
            m.objTile = o[2];
            m.objFlags = o[3];
            m.phase = ObjB2;
            return false;
        }
        case ObjB2:
            m.phase = ObjC;
            return false;
        case ObjC:
        case ObjD: {
            if (m.phase == ObjD) m.duringObjFetch = false;
            const bool tall = lcdc_ & 4;
            int row = (line_ - m.objY[m.spriteCount - 1]) & (tall ? 15 : 7);
            if (m.objFlags & 0x40) row ^= tall ? 15 : 7;
            const int address = (tall ? m.objTile & 0xFE : m.objTile) * 16 + row * 2;
            const uint8_t* bank = vram[color_ && (m.objFlags & 8) ? 1 : 0];
            if (m.phase == ObjC) {
                m.objData[0] = bank[address];
                m.phase = ObjC2;
                return false;
            }
            m.objData[1] = bank[address + 1];
            // Over the sprite pixels already in the FIFO only where those are clear (or,
            // with the Color's OAM priority, where this one comes first in OAM).
            while (m.objSize < 8) {
                const int slot = (m.objHead + m.objSize++) & 7;
                m.objIndex[slot] = m.objAttr[slot] = m.objPrio[slot] = 0;
                m.objOam[slot] = 0;
            }
            const uint8_t n = m.sprites[m.spriteCount - 1];
            const uint8_t priority = (opri_ & 1) ? 0 : n;
            const uint8_t attr = static_cast<uint8_t>((m.objFlags & 0x80) | (color_ ? m.objFlags & 7 : (m.objFlags >> 4) & 1));
            for (int p = 0; p < 8; ++p) {
                const int bit = m.objFlags & 0x20 ? p : 7 - p;
                const uint8_t index = static_cast<uint8_t>(((m.objData[0] >> bit) & 1) | ((m.objData[1] >> bit) & 1) << 1);
                const int slot = (m.objHead + p) & 7;
                if (index && (!m.objIndex[slot] || m.objPrio[slot] > priority)) {
                    m.objIndex[slot] = index;
                    m.objAttr[slot] = attr;
                    m.objPrio[slot] = priority;
                    m.objOam[slot] = n;
                }
            }
            --m.spriteCount;
            m.phase = AfterObj;
            return false;
        }
        case ObjC2:
            m.phase = ObjD;
            return false;
        default:
            return false;
    }
    m.duringObjFetch = false;
    renderPixel(m);
    advanceFetcher(m);
    if (m.pos == 160) {
        m.phase = Idle;
        return true;
    }
    m.phase = Loop;
    return false;
}

int Ppu::mode3Shift() const {
    if (doubleSpeed_) return line_ == 0 ? 2 : 4;
    return line_ == 0 && color_ ? 0 : 4;
}

int Ppu::mode3Left() const {
    M3 m = m3_;
    int n = 1;
    while (!const_cast<Ppu*>(this)->mode3Dot(m) && n < kDotsPerLine) ++n;
    return n;
}

void Ppu::finishLine() {
    M3& m = m3_;
    // The window: on the Game Boy, WX 166 leaves it on for the next line.
    if (line_ == kScreenHeight - 1) m.windowY = 0xFF;
    if (!color_ && wyHit_ && (lcdc_ & 0x20) && wx_ == 166) {
        m.wxTriggered = true;
        m.windowTileX = 1;
        ++m.windowY;
    } else {
        m.wxTriggered = false;
    }
    if (!drawing_ || !frame_) return;
    VideoFrame& f = *frame_;
    const int y = line_;
    // If the screen fell behind, the rest of the line repeats the last pixel.
    for (; m.lcdX < kScreenWidth; ++m.lcdX) {
        const size_t i = static_cast<size_t>(y + originY_) * VideoFrame::kMaxWidth + static_cast<size_t>(m.lcdX + originX_);
        if (sgb_) shades_[y * kScreenWidth + m.lcdX] = m.lcdX ? shades_[y * kScreenWidth + m.lcdX - 1] : 0;
        f.rgba[i] = lastColour_;
        f.info[i] = Pixel{};
        f.planeB[i] = f.planeA[i] = f.sprites[i] = 0;
        f.planeBInfo[i] = f.planeAInfo[i] = f.spriteInfo[i] = Pixel{};
    }
    const bool bgOn = color_ || (lcdc_ & 1);
    const int backdropShade = bgOn ? bgp_ & 3 : 0;
    f.backdrop[static_cast<size_t>(y + originY_)] =
        color_ ? bgRgb(0, 0) : sgb_ ? sgb_->colour(0, y, backdropShade) : look_.bg[static_cast<size_t>(backdropShade)];
    if (y == kScreenHeight / 2) unwrappedScx_ += static_cast<int8_t>(scx_ - static_cast<uint8_t>(unwrappedScx_));
    const int16_t scroll =
        static_cast<int16_t>(-(unwrappedScx_ + static_cast<int8_t>(scx_ - static_cast<uint8_t>(unwrappedScx_))));
    f.lines[static_cast<size_t>(y + originY_)] = {scroll, scroll, true};
}

void Ppu::run(int dots, uint8_t& irq) {
    M3& m = m3_;
    for (int n = 0; n < dots; ++n) {
        if (!(lcdc_ & 0x80)) {
            if (++offDots_ >= kDotsPerFrame) {
                offDots_ = 0;
                blankFrame();
                frameDone_ = true;
            }
            continue;
        }
        ++dot_;
        if (line_ < kScreenHeight) {
            // STAT shows each mode a cycle after the interrupts see it start.
            // The pixels come out mode3Shift() dots later than mode 3 seems to start and
            // end to the interrupts and STAT, so the end is worked out ahead.
            if (dot_ < 84) {
                // Mode 2 looks at an OAM entry each 2 dots.
                if (dot_ == 1) m.spriteCount = 0;
                if (!firstLine_ && dot_ >= 3 && (dot_ & 1) && dot_ < 83) scanSprite((dot_ - 3) / 2);
            } else if (dot_ == 84) {
                if (firstLine_) {
                    m.spriteCount = 0;
                    for (int i = 0; i < 40; ++i) scanSprite(i);
                }
                mode3End_ = kDotsPerLine;
                m0Early_ = false;
                m0At_ = -1;
                shift_ = static_cast<uint8_t>(mode3Shift());
                setMode(3, irq);
            }
            const int shift = shift_;
            if (dot_ == 84 + shift) {
                startMode3();
            } else if (m.phase != Idle && dot_ > 84) {
                bool m0 = false;
                if (mode3Dot(m)) {
                    finishLine();
                    m0 = !m0Early_;
                } else if (!m0Early_ && shift > 0 && m.pos >= 160 - shift - 4 && m.pos < 160) {
                    // The horizontal blank's interrupt comes shift dots before mode 3's
                    // last pixel, so it is worked out ahead (again if a register changed).
                    if (m0At_ < 0) m0At_ = dot_ + mode3Left() - shift;
                    m0 = m0Early_ = dot_ >= m0At_;
                }
                if (m0) {
                    mode3End_ = dot_;
                    if ((stat_ & 0x08) && !statLine_) irq |= Stat;
                    statLine_ = statLine_ || (stat_ & 0x08);
                }
            }
            if (dot_ == mode3End_ + 1) {
                setMode(0, irq);
                hblank_ = true;
            }
        } else if (line_ == 153 && dot_ == 4) {
            ly_ = 0;  // the last line reads as line 0 almost from its start
            updateStat(irq);
        }
        if (dot_ == 4) lineStart_ = false;
        if (dot_ < kDotsPerLine) continue;
        dot_ = 0;
        firstLine_ = false;
        line_ = (line_ + 1) % kLines;
        ly_ = static_cast<uint8_t>(line_);
        if (line_ < kScreenHeight) {
            if (line_ == 0) {
                wyHit_ = false;
                m.windowY = 0xFF;
            }
            // The window's line comparison only runs with the window on.
            if (ly_ == wy_ && (lcdc_ & 0x20)) wyHit_ = true;
            setMode(2, irq);
            // For its first cycle a line shows mode 0 and no LY=LYC in STAT.
            lineStart_ = line_ > 0;
        } else if (line_ == kScreenHeight) {
            irq |= VBlank;
            frameDone_ = true;
            // The OAM interrupt also fires as the vertical blank starts.
            if ((stat_ & 0x20) && !statLine_) irq |= Stat;
            setMode(1, irq);
        } else {
            updateStat(irq);
        }
    }
}

uint8_t Ppu::read(uint16_t address) const {
    switch (address) {
        case 0xFF40: return lcdc_;
        case 0xFF41: {
            const int mode = (lcdc_ & 0x80) && !lineStart_ ? (firstLine_ && mode_ == 2 ? 0 : mode_) : 0;
            return static_cast<uint8_t>(0x80 | (stat_ & 0x78) | (lycFlag_ && !lineStart_ ? 4 : 0) | mode);
        }
        case 0xFF42: return scy_;
        case 0xFF43: return scx_;
        case 0xFF44: return ly_;
        case 0xFF45: return lyc_;
        case 0xFF47: return bgp_;
        case 0xFF48: return obp_[0];
        case 0xFF49: return obp_[1];
        case 0xFF4A: return wy_;
        case 0xFF4B: return wx_;
        default: break;
    }
    if (!color_) return 0xFF;
    switch (address) {
        case 0xFF4F: return 0xFE | vramBank;
        case 0xFF68: return bcps_ | 0x40;
        // The palettes are the picture processor's while it draws.
        case 0xFF69:
            return palBlocked() ? 0xFF : bgPal_[bcps_ & 63];
        case 0xFF6A: return ocps_ | 0x40;
        case 0xFF6B: return palBlocked() ? 0xFF : obPal_[ocps_ & 63];
        case 0xFF6C: return 0xFE | opri_;
        default: return 0xFF;
    }
}

void Ppu::write(uint16_t address, uint8_t value, uint8_t& irq) {
    M3& m = m3_;
    m0At_ = -1;
    switch (address) {
        case 0xFF40: {
            const bool was = lcdc_ & 0x80;
            lcdc_ = value;
            if (was && !(value & 0x80)) {
                line_ = dot_ = 0;
                ly_ = 0;
                mode_ = 0;
                offDots_ = 0;
                m.phase = Idle;
                statLine_ = (stat_ & 0x40) && lycFlag_;
            } else if (!was && (value & 0x80)) {
                // The first line starts 4 dots late, and with no OAM search.
                line_ = 0;
                dot_ = 4;
                ly_ = 0;
                mode_ = 2;
                firstLine_ = true;
                lineStart_ = false;
                wyHit_ = wy_ == 0;
                m.windowY = 0xFF;
                m.wxTriggered = false;
                m.phase = Idle;
                // The first line has no OAM search: what reads as mode 2 is mode 0.
                const int saved = stat_;
                if (stat_ & 0x20) stat_ &= ~0x20;
                updateStat(irq);
                stat_ = static_cast<uint8_t>(saved);
            }
            // Turning the window on compares LY with WY again.
            if ((value & 0xA0) == 0xA0 && ly_ == wy_ && line_ < kScreenHeight) wyHit_ = true;
            return;
        }
        case 0xFF41:
            // The Game Boy's STAT bug: the write sets every source for a moment, which
            // fires the interrupt in the horizontal and vertical blanks.
            if (!color_ && (lcdc_ & 0x80) && (mode_ == 0 || mode_ == 1) && !statLine_) irq |= Stat;
            stat_ = value & 0x78;
            if (lcdc_ & 0x80) {
                updateStat(irq);
            } else {
                // Off, the LY=LYC result it kept still drives the interrupt line.
                const bool line = (stat_ & 0x40) && lycFlag_;
                if (line && !statLine_) irq |= Stat;
                statLine_ = line;
            }
            return;
        case 0xFF42: scy_ = value; return;
        case 0xFF43: scx_ = value; return;
        case 0xFF44: return;
        case 0xFF45:
            lyc_ = value;
            if (lcdc_ & 0x80) updateStat(irq);
            return;
        case 0xFF47: bgp_ = value; return;
        case 0xFF48: obp_[0] = value; return;
        case 0xFF49: obp_[1] = value; return;
        case 0xFF4A: wy_ = value; return;
        case 0xFF4B: wx_ = value; return;
        default: break;
    }
    if (!color_) return;
    switch (address) {
        case 0xFF4F: vramBank = value & 1; break;
        case 0xFF68: bcps_ = value & 0xBF; break;
        case 0xFF69:
            // Blocked while it draws, but the index still moves on.
            if (!palBlocked()) {
                bgPal_[bcps_ & 63] = value;
                cacheColour(false, (bcps_ & 63) >> 1);
            }
            if (bcps_ & 0x80) bcps_ = static_cast<uint8_t>(0x80 | ((bcps_ + 1) & 63));
            break;
        case 0xFF6A: ocps_ = value & 0xBF; break;
        case 0xFF6B:
            if (!palBlocked()) {
                obPal_[ocps_ & 63] = value;
                cacheColour(true, (ocps_ & 63) >> 1);
            }
            if (ocps_ & 0x80) ocps_ = static_cast<uint8_t>(0x80 | ((ocps_ + 1) & 63));
            break;
        case 0xFF6C: opri_ = value & 1; break;
        default: break;
    }
}

void Ppu::blankFrame() {
    if (!drawing_ || !frame_) return;
    VideoFrame& f = *frame_;
    for (int y = 0; y < kScreenHeight; ++y) {
        f.backdrop[static_cast<size_t>(y + originY_)] = color_ ? 0xFFFFFFFFu : sgb_ ? sgb_->colour(0, y, 0) : look_.bg[0];
        f.lines[static_cast<size_t>(y + originY_)] = {0, 0, false};
        for (int x = 0; x < kScreenWidth; ++x) {
            const uint32_t white = color_ ? 0xFFFFFFFFu : sgb_ ? sgb_->colour(x, y, 0) : look_.bg[0];
            if (sgb_) shades_[y * kScreenWidth + x] = 0;
            const size_t i = static_cast<size_t>(y + originY_) * VideoFrame::kMaxWidth + static_cast<size_t>(x + originX_);
            f.rgba[i] = white;
            f.info[i] = Pixel{};
            f.planeB[i] = f.planeA[i] = f.sprites[i] = 0;
            f.planeBInfo[i] = f.planeAInfo[i] = f.spriteInfo[i] = Pixel{};
        }
    }
}

}  // namespace plumnin::gb
