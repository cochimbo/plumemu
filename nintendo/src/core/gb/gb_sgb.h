#pragma once

#include <array>
#include <cstdint>

#include "core/state_io.h"
#include "core/video_frame.h"
#include "gb_look.h"

namespace plumnin::gb {

// The Super Game Boy's side of the cartridge: the Super Nintendo program that colours the
// Game Boy's four shades and draws a border around its screen. The game talks to it through
// the joypad port (writes to P1 pulse bits of 16-byte packets), and sends bigger data (palettes,
// the border) by drawing it on the screen, which the Super Game Boy reads back.
//
// The picture is 256x224 like a Super Nintendo's: the Game Boy's 160x144 in the middle, from
// (48, 40), and the border around it.
class Sgb {
public:
    static constexpr int kWidth = 256, kHeight = 224;
    static constexpr int kGameX = 48, kGameY = 40;

    // A new game: the palette the Super Game Boy gives it (by the header), a border of its own
    // for the games that bring none. `sgb2` only changes the default border's "2".
    void reset(bool sgb2, const uint8_t* header);
    // Every game palette the game sends is ignored, and `shades` are shown (a palette chosen
    // by the player); off, the game's own.
    void setForced(bool on, const Shades& shades);

    // A write to the joypad register, with the bits as the game wrote them.
    void write(uint8_t p1);
    // The low nibble a read of the joypad register gives with both lines high: the number
    // of the player the pad is, when the game asked for more than one (0xF without).
    bool multiplayer() const { return players_ > 1; }
    uint8_t player() const { return current_; }
    uint8_t playerId() const { return static_cast<uint8_t>(0xF - current_); }

    // The colour of a pixel of the Game Boy's screen with this shade (0 lightest).
    uint32_t colour(int x, int y, int shade) const {
        return colours_[(attr_[(y >> 3) * 20 + (x >> 3)] & 3) * 4 + (shade & 3)];
    }
    // The Game Boy's picture at the end of a frame: `shades` are its 160x144 shades. Data the game
    // sent is read from it, a few frames after the command.
    void endFrame(const uint8_t* shades);
    // The border and the screen's mask, drawn over the frame the picture processor drew.
    void compose(plum::VideoFrame& frame);

    template <class Ar>
    void state(Ar& ar) {
        ar(command_, writeIndex_, readyForWrite_, readyForStop_, players_, current_, mask_, countdown_, dest_,
           palettes_, ram_, attr_, files_, tiles_, map_, borderPal_, pendingTiles_, pendingMap_, pendingPal_,
           customBorder_, forced_, forcedShades_, lastSel_);
        refresh();
    }

private:
    void command();
    void palettesFrom(int first, int second);
    void loadFile(int index);
    void refresh();

    uint8_t command_[16 * 7] = {};
    uint16_t writeIndex_ = 0;
    bool readyForWrite_ = false, readyForStop_ = false;
    uint8_t players_ = 1, current_ = 0;
    uint8_t mask_ = 0;  // 0 off, 1 freeze, 2 black, 3 colour 0
    uint8_t countdown_ = 0, dest_ = 0;
    uint16_t palettes_[16] = {};          // the four palettes in use, RGB555
    uint16_t ram_[512 * 4] = {};          // the 512 the game sent with PAL_TRN
    uint8_t attr_[20 * 18] = {};          // the palette (0-3) of each 8x8 of the screen
    uint8_t files_[45 * 90] = {};         // the attribute files the game sent with ATTR_TRN
    uint8_t tiles_[256 * 32] = {}, pendingTiles_[256 * 32] = {};  // the border's tiles, 4 bits a pixel
    uint16_t map_[32 * 32] = {}, pendingMap_[32 * 32] = {};
    uint16_t borderPal_[64] = {}, pendingPal_[64] = {};
    bool customBorder_ = false;
    bool forced_ = false;
    Shades forcedShades_{};
    uint32_t colours_[16] = {};
    uint32_t frozen_[160 * 144] = {};
    bool haveFrozen_ = false;
    bool sgb2_ = false;
    uint8_t lastSel_ = 3;  // the select lines of the last write to P1
};

}  // namespace plumnin::gb
