#include "video.h"

#include <algorithm>
#include <cstring>

namespace plumneo {

namespace {

// Which of a tile's 16 columns are drawn at each horizontal shrink (SCB2's 0-15).
constexpr uint8_t kZoomX[16][16] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0}, {0, 0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0},
    {0, 0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 0}, {0, 0, 1, 0, 1, 0, 1, 0, 1, 0, 0, 0, 1, 0, 1, 0},
    {0, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0}, {1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0},
    {1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 1, 0, 1, 0, 1, 0}, {1, 0, 1, 1, 1, 0, 1, 0, 1, 1, 1, 0, 1, 0, 1, 0},
    {1, 0, 1, 1, 1, 0, 1, 0, 1, 1, 1, 0, 1, 0, 1, 1}, {1, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 0, 1, 0, 1, 1},
    {1, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1}, {1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1},
    {1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1}, {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1},
};

// A chain of sprites at least this many wide is a background: the pseudo-3D view puts
// it on the back plane, and the rest on the sprites' plane.
constexpr int kBackgroundChain = 10;

// Whether a sprite `rows` tiles tall, starting at line `y`, is on `line`. One of 32 rows
// or more is on every line: the hardware's line counter goes round its 512 lines inside it
// (World Heroes Perfect's stages and its character select stand on sprites of 33 rows).
bool onLine(int line, int y, int rows) { return rows >= 0x20 || ((line - y) & 0x1FF) < rows * 16; }

}  // namespace

void Video::setRoms(const std::vector<uint8_t>* sprites, const std::vector<uint8_t>* fix, const std::vector<uint8_t>* biosFix,
                    const std::vector<uint8_t>* zoom) {
    sprites_ = sprites;
    fix_ = fix;
    biosFix_ = biosFix;
    zoom_ = zoom;
    uint32_t tiles = sprites && !sprites->empty() ? static_cast<uint32_t>(sprites->size() / 128) : 1;
    uint32_t mask = 1;
    while (mask < tiles) mask <<= 1;
    tileMask_ = mask - 1;
}

void Video::reset() {
    vram_.fill(0);
    address_ = modulo_ = readBuffer_ = 0;
    animSpeed_ = 0;
    animDisabled_ = false;
    animCounter_ = animFrames_ = 0;
    paletteBank_ = 0;
    shadow_ = false;
    fixCart_ = false;
}

void Video::setAddress(uint16_t a) {
    address_ = (a & 0x8000) ? static_cast<uint16_t>(a & 0x87FF) : a;
    readBuffer_ = vram_[vramIndex(address_)];
}

void Video::writeData(uint16_t v) {
    vram_[vramIndex(address_)] = v;
    // A15 stays as it is: the upper RAM's address wraps within it.
    address_ = static_cast<uint16_t>((address_ & 0x8000) | ((address_ + modulo_) & 0x7FFF));
    readBuffer_ = vram_[vramIndex(address_)];
}

void Video::vblank() {
    if (animFrames_ == 0) {
        ++animCounter_;
        animFrames_ = animSpeed_;
    } else {
        --animFrames_;
    }
}

uint32_t Video::colour(uint16_t c) const {
    // R, G and B of five bits each (the low one apart, in bits 14-12), and the dark bit,
    // which takes a little off all three (a sixteenth, about what its resistor does).
    const int dark = c >> 15;
    const int r = ((c >> 14) & 1) | ((c >> 7) & 0x1E);
    const int g = ((c >> 13) & 1) | ((c >> 3) & 0x1E);
    const int b = ((c >> 12) & 1) | ((c << 1) & 0x1E);
    auto level = [&](int v) {
        int l = v * 255 / 31;
        if (dark) l -= l / 16;
        if (shadow_) l /= 2;
        return static_cast<uint32_t>(l);
    };
    return 0xFF000000u | level(r) << 16 | level(g) << 8 | level(b);
}

void Video::paletteWrite(uint32_t index, uint16_t v) {
    const size_t i = bankIndex(index);
    palette_[i] = v;
    rgb_[i] = colour(v);
}

void Video::clearPalettes() {
    palette_.fill(0);
    recolour();
}

void Video::setShadow(bool on) {
    if (on == shadow_) return;
    shadow_ = on;
    recolour();
}

void Video::recolour() {
    for (size_t i = 0; i < palette_.size(); ++i) rgb_[i] = colour(palette_[i]);
}

uint8_t Video::spritePixel(uint32_t code, int row, int column) const {
    // A tile is 128 bytes: the right half (columns 8-15) first, then the left, each 16
    // rows of four bytes (bitplanes 0 and 2 from the first chip of the pair, 1 and 3 from
    // the second, interleaved: 0, 2, 1, 3), the leftmost pixel in bit 0.
    const size_t base = static_cast<size_t>(code) * 128 + (column < 8 ? 0x40 : 0x00) + static_cast<size_t>(row) * 4;
    if (base + 3 >= sprites_->size()) return 0;
    const uint8_t* p = sprites_->data() + base;
    const int bit = column & 7;
    return static_cast<uint8_t>(((p[0] >> bit) & 1) | (((p[2] >> bit) & 1) << 1) | (((p[1] >> bit) & 1) << 2) |
                                (((p[3] >> bit) & 1) << 3));
}

void Video::setupFrame(plum::VideoFrame& f) {
    f.width = kWidth;
    f.height = kHeight;
    f.aspectLines = kHeight;
    f.wideLeft = f.wideRight = 0;
    f.interlaced = false;
    f.oneBackground = false;
}

void Video::renderLine(int line, plum::VideoFrame& f) {
    using plum::Layer;
    using plum::Pixel;
    using plum::Shade;
    const int row = line - kFirstLine;
    if (row < 0 || row >= kHeight) return;
    const size_t at = static_cast<size_t>(row) * plum::VideoFrame::kMaxWidth;
    const uint32_t* pens = rgb_.data() + paletteBank_ * 0x1000;
    const uint32_t backdrop = pens[0xFFF];
    f.backdrop[static_cast<size_t>(row)] = backdrop;
    f.lines[static_cast<size_t>(row)] = {0, 0, true};

    // What each layer has at each column, before they are put together.
    uint32_t back[kWidth], front[kWidth], fix[kWidth];
    Pixel backInfo[kWidth], frontInfo[kWidth], fixInfo[kWidth];
    std::fill(std::begin(back), std::end(back), 0u);
    std::fill(std::begin(front), std::end(front), 0u);
    std::fill(std::begin(fix), std::end(fix), 0u);
    std::fill(std::begin(backInfo), std::end(backInfo), Pixel{});
    std::fill(std::begin(frontInfo), std::end(frontInfo), Pixel{});
    std::fill(std::begin(fixInfo), std::end(fixInfo), Pixel{});

    // The sprites on this line, in order, up to 96 (the hardware's list).
    uint16_t list[kSpritesPerLine + 1];
    int count = 0;
    {
        int y = 0, rows = 0;
        for (int n = 0; n < kSprites && count < kSpritesPerLine; ++n) {
            const uint16_t yc = vram_[0x8200 + static_cast<size_t>(n)];
            if (!(yc & 0x40)) {
                y = 0x200 - (yc >> 7);
                rows = yc & 0x3F;
            }
            if (rows == 0 || !onLine(line, y, rows)) continue;
            list[count++] = static_cast<uint16_t>(n);
        }
    }
    // The hardware draws one more entry after the last (sprite 0 when the list is short),
    // which is what lets a chain's last sprite show.
    int last = count;
    if (count < kSpritesPerLine) list[count] = 0;
    else last = count - 1;

    if (sprites_ && !sprites_->empty() && zoom_ && !zoom_->empty()) {
        // How long each chain is, to tell backgrounds from the rest.
        int chainLen[kSpritesPerLine + 1];
        for (int i = last; i >= 0; --i) {
            const bool nextSticky = i < last && (vram_[0x8200 + list[i + 1]] & 0x40) != 0;
            chainLen[i] = 1 + (nextSticky ? chainLen[i + 1] : 0);
        }
        int y = 0, x = 0, rows = 0, zoomY = 0, zoomX = 0;
        bool background = false;
        for (int i = 0; i <= last; ++i) {
            const uint16_t n = list[i] & 0x1FF;
            const uint16_t yc = vram_[0x8200 + n];
            const uint16_t zc = vram_[0x8000 + n];
            if (yc & 0x40) {
                x = (x + zoomX + 1) & 0x1FF;
                zoomX = (zc >> 8) & 0x0F;
            } else {
                y = 0x200 - (yc >> 7);
                x = vram_[0x8400 + n] >> 7;
                zoomY = zc & 0xFF;
                zoomX = (zc >> 8) & 0x0F;
                rows = yc & 0x3F;
                background = chainLen[i] >= kBackgroundChain;
            }
            if (x >= 0x140 && x <= 0x1F0) continue;
            if (rows == 0 || !onLine(line, y, rows)) continue;
            const int spriteLine = (line - y) & 0x1FF;
            int zoomLine = spriteLine & 0xFF;
            bool invert = (spriteLine & 0x100) != 0;
            if (invert) zoomLine ^= 0xFF;
            if (rows > 0x20) {
                zoomLine = zoomLine % ((zoomY + 1) << 1);
                if (zoomLine > zoomY) {
                    zoomLine = ((zoomY + 1) << 1) - 1 - zoomLine;
                    invert = !invert;
                }
            }
            const uint8_t yt = (*zoom_)[static_cast<size_t>((zoomY << 8) | zoomLine) % zoom_->size()];
            int tileRow = yt & 0x0F;
            int tile = yt >> 4;
            if (invert) {
                tileRow ^= 0x0F;
                tile ^= 0x1F;
            }
            const size_t entry = (static_cast<size_t>(n) << 6) | (static_cast<size_t>(tile) << 1);
            const uint16_t attr = vram_[entry + 1];
            uint32_t code = static_cast<uint32_t>((attr << 12) & 0xF0000) | vram_[entry];
            if (!animDisabled_) {
                if (attr & 0x08) code = (code & ~7u) | (animCounter_ & 7u);
                else if (attr & 0x04) code = (code & ~3u) | (animCounter_ & 3u);
            }
            code &= tileMask_;
            if (attr & 0x02) tileRow ^= 0x0F;
            const bool hflip = (attr & 0x01) != 0;
            const uint32_t* linePens = pens + (attr >> 8) * 16;
            uint32_t* out = background ? back : front;
            Pixel* info = background ? backInfo : frontInfo;
            const uint8_t palette = static_cast<uint8_t>(attr >> 8);
            int px = x >= 0x1F0 ? x - 0x200 : x;
            for (int c = 0; c < 16; ++c) {
                if (!kZoomX[zoomX][c]) continue;
                if (px >= 0 && px < kWidth) {
                    const uint8_t v = spritePixel(code, tileRow, hflip ? 15 - c : c);
                    if (v) {
                        out[px] = linePens[v];
                        info[px] = Pixel{static_cast<uint8_t>((palette & 0x0F) << 4 | v), background ? Layer::Back : Layer::Sprite,
                                         false, Shade::Normal, static_cast<uint16_t>(code)};
                        // A later sprite covers both layers' earlier pixels.
                        if (background) {
                            front[px] = 0;
                            frontInfo[px] = Pixel{};
                        }
                    }
                }
                ++px;
            }
        }
    }

    // The fix layer: 40 columns of 8x8 tiles, the map column by column.
    const std::vector<uint8_t>* fixRom = fixCart_ ? fix_ : biosFix_;
    if (fixRom && !fixRom->empty()) {
        static constexpr int kOffsets[4] = {0x10, 0x18, 0x00, 0x08};
        const size_t size = fixRom->size();
        const int tileRow = line >> 3;
        // The later cartridges' chips give the fix layer up to four banks of 4096 tiles,
        // chosen by words the game keeps in an unseen corner of its map ($7500~$75DF), with
        // the bank's two bits turned over (11 is bank 0).
        const bool banked = fixCart_ && fixBankType_ != 0 && size > 0x20000;
        int rowBank = 0;
        if (banked && fixBankType_ == 1) {
            // Per row of tiles: a flag ($0200) and the bank for each pair of rows, the
            // bank kept until a row changes it.
            int bank = 0, y = 0;
            for (int k = 0; y <= tileRow && k < 0x40; k += 2) {
                if (vram_[0x7500 + static_cast<size_t>(k)] == 0x0200 && (vram_[0x7580 + static_cast<size_t>(k)] & 0xFF00) == 0xFF00) {
                    bank = vram_[0x7580 + static_cast<size_t>(k)] & 3;
                    if (y++ == tileRow) break;
                }
                if (y++ == tileRow) break;
            }
            rowBank = bank ^ 3;
        }
        for (int col = 0; col < 40; ++col) {
            const uint16_t m = vram_[0x7000 + static_cast<size_t>(col) * 32 + static_cast<size_t>(tileRow)];
            uint32_t code = m & 0x0FFF;
            if (banked) {
                if (fixBankType_ == 1) {
                    code += 0x1000u * static_cast<uint32_t>(rowBank);
                } else if (tileRow > 0) {
                    // Per tile: a word for six columns of a row, two bits a column.
                    const uint16_t w = vram_[0x7500 + static_cast<size_t>(tileRow - 1) + 0x20 * static_cast<size_t>(col / 6)];
                    code += 0x1000u * static_cast<uint32_t>(((w >> ((5 - col % 6) * 2)) & 3) ^ 3);
                }
            }
            const uint32_t* charPens = pens + (m >> 12) * 16;
            const size_t base = (static_cast<size_t>(code) << 5) | static_cast<size_t>(line & 7);
            for (int k = 0; k < 4; ++k) {
                const uint8_t data = (*fixRom)[(base + static_cast<size_t>(kOffsets[k])) % size];
                const int px = col * 8 + k * 2;
                const uint8_t lo = data & 0x0F, hi = data >> 4;
                if (lo) {
                    fix[px] = charPens[lo];
                    fixInfo[px] = Pixel{static_cast<uint8_t>((m >> 12) << 4 | lo), Layer::Window, true, Shade::Normal, static_cast<uint16_t>(code)};
                }
                if (hi) {
                    fix[px + 1] = charPens[hi];
                    fixInfo[px + 1] = Pixel{static_cast<uint8_t>((m >> 12) << 4 | hi), Layer::Window, true, Shade::Normal, static_cast<uint16_t>(code)};
                }
            }
        }
    }

    for (int x = 0; x < kWidth; ++x) {
        const size_t i = at + static_cast<size_t>(x);
        f.planeB[i] = back[x];
        f.planeBInfo[i] = backInfo[x];
        f.sprites[i] = front[x];
        f.spriteInfo[i] = frontInfo[x];
        f.planeA[i] = fix[x];
        f.planeAInfo[i] = fixInfo[x];
        if (fix[x]) {
            f.rgba[i] = fix[x];
            f.info[i] = fixInfo[x];
        } else if (front[x]) {
            f.rgba[i] = front[x];
            f.info[i] = frontInfo[x];
        } else if (back[x]) {
            f.rgba[i] = back[x];
            f.info[i] = backInfo[x];
        } else {
            f.rgba[i] = backdrop;
            f.info[i] = Pixel{};
        }
    }
}

}  // namespace plumneo
