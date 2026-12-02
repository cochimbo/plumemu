// The Neo Geo's picture: the LSPC's video RAM (the sprites' tile maps, their sizes and
// positions, and the fix layer's map), the palettes, and the two layers it draws from
// the cartridge's ROMs: up to 381 sprites (96 on a line) of 16x16 tiles, shrunk as the
// L0 ROM says, and the fix layer of 8x8 tiles in front of them.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "core/state_io.h"
#include "core/video_frame.h"

namespace plumneo {

class Video {
public:
    static constexpr int kWidth = 320;
    static constexpr int kHeight = 224;
    static constexpr int kFirstLine = 16;  // the first line shown, of the 264
    static constexpr size_t kVramWords = 0x8800;
    static constexpr int kSprites = 381;
    static constexpr int kSpritesPerLine = 96;

    // The graphics: the sprites' C ROMs as the console reads them (each pair of chips
    // interleaved byte by byte), the cartridge's fix layer (S ROM), the BIOS's (SFIX) and
    // the L0 ROM with the vertical shrink tables. Kept by the console.
    void setRoms(const std::vector<uint8_t>* sprites, const std::vector<uint8_t>* fix, const std::vector<uint8_t>* biosFix,
                 const std::vector<uint8_t>* zoom);
    void reset();

    // The LSPC's registers: 0 address, 1 data (read and write), 2 modulo.
    void setAddress(uint16_t a);
    void writeData(uint16_t v);
    uint16_t readData() const { return readBuffer_; }
    void setModulo(uint16_t m) { modulo_ = m; }
    uint16_t modulo() const { return modulo_; }
    // REG_LSPCMODE's video half: auto-animation speed and on/off.
    void setMode(uint16_t v) {
        animSpeed_ = static_cast<uint8_t>(v >> 8);
        animDisabled_ = (v & 0x08) != 0;
    }
    uint8_t animationCounter() const { return animCounter_; }
    // Once a frame, at the start of vertical blank: the auto-animation counter.
    void vblank();

    // The palette RAM, two banks of 4096 colours: the 68000 sees the one chosen.
    uint16_t paletteRead(uint32_t index) const { return palette_[bankIndex(index)]; }
    void paletteWrite(uint32_t index, uint16_t v);
    void clearPalettes();
    void setPaletteBank(int bank) { paletteBank_ = bank & 1; }
    void setShadow(bool on);
    void setFixFromCartridge(bool cart) { fixCart_ = cart; }
    bool fixFromCartridge() const { return fixCart_; }
    // How the cartridge banks its fix tiles: 0 not at all, 1 by rows (Garou), 2 by tiles
    // (King of Fighters 2000 and 2003, SNK vs. Capcom, Matrimelee).
    void setFixBankType(int type) { fixBankType_ = type; }
    int fixBankType() const { return fixBankType_; }

    // Draws line `line` (0-263; 16-239 are shown) into the frame.
    void renderLine(int line, plum::VideoFrame& frame);
    // The picture's size and kind, set once.
    static void setupFrame(plum::VideoFrame& frame);

    const uint16_t* vram() const { return vram_.data(); }
    uint16_t* vram() { return vram_.data(); }

    template <class Ar>
    void serialize(Ar& ar) {
        ar(vram_, palette_, address_, modulo_, readBuffer_, animSpeed_, animDisabled_, animCounter_, animFrames_, paletteBank_,
           shadow_, fixCart_);
        if constexpr (Ar::kLoading) recolour();
    }

private:
    size_t bankIndex(uint32_t index) const { return static_cast<size_t>(paletteBank_) * 0x1000 + (index & 0xFFF); }
    static size_t vramIndex(uint32_t a) { return (a & 0x8000) ? 0x8000 | (a & 0x7FF) : a & 0x7FFF; }
    void recolour();
    uint32_t colour(uint16_t c) const;
    // The pixel (0-15) of a sprite tile's row: tile `code`, row 0-15, column 0-15.
    uint8_t spritePixel(uint32_t code, int row, int column) const;

    const std::vector<uint8_t>* sprites_ = nullptr;
    const std::vector<uint8_t>* fix_ = nullptr;
    const std::vector<uint8_t>* biosFix_ = nullptr;
    const std::vector<uint8_t>* zoom_ = nullptr;
    uint32_t tileMask_ = 0;  // sprite tiles, a power of two minus one

    std::array<uint16_t, kVramWords> vram_{};
    std::array<uint16_t, 0x2000> palette_{};
    std::array<uint32_t, 0x2000> rgb_{};
    uint16_t address_ = 0, modulo_ = 0, readBuffer_ = 0;
    uint8_t animSpeed_ = 0;
    bool animDisabled_ = false;
    uint8_t animCounter_ = 0, animFrames_ = 0;
    int32_t paletteBank_ = 0;
    bool shadow_ = false;
    bool fixCart_ = false;
    int fixBankType_ = 0;
};

}  // namespace plumneo
