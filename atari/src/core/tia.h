// The 2600's TIA: the picture (the playfield, two players, two missiles and the ball, their
// collisions and their moves), the sound's two channels and the fire buttons. Run one colour
// clock at a time, three for each of the processor's cycles; a line is 228 of them, the
// first 68 the horizontal blank.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace plumatari {

class Tia {
public:
    static constexpr int kLineClocks = 228;
    static constexpr int kHBlank = 68;
    static constexpr int kWidth = 160;
    static constexpr int kMaxLines = 320;  // a frame longer than this ends anyway

    // What each pixel of a line shows: its colour (the register's value) and the object.
    enum Object : uint8_t { Background, Playfield, Ball, Missile1, Player1, Missile0, Player0, Blank };
    struct Pixel {
        uint8_t color;
        Object object;
    };

    Tia();
    void reset();

    // The registers: `address` is the bus's (the low 6 bits written, the low 4 read).
    // `bus` is what the data bus held, which the bits a read leaves undriven keep.
    uint8_t read(uint16_t address, uint8_t bus) const;
    void write(uint16_t address, uint8_t value);

    void tick();
    // WSYNC was written: the processor waits for the start of the next line.
    bool waitingForSync() const { return wsync_; }
    void releaseSync() { wsync_ = false; }
    int clock() const { return clock_; }  // 0-227 in the line

    // The frame: VSYNC started a new one (or it ran too long), with `lines()` lines.
    bool frameDone() const { return frameDone_; }
    void startFrame();
    int lines() const { return line_; }
    int lastFrameLines() const { return lastLines_; }
    const Pixel* line(int y) const { return &pixels_[static_cast<size_t>(y) * kWidth]; }
    bool lineBlanked(int y) const { return blanked_[static_cast<size_t>(y)] != 0; }

    // The fire buttons (INPT4, INPT5) and the paddles' lines (INPT0-3: charged or not).
    void setFire(int player, bool pressed) { fire_[player & 1] = pressed; }
    void setPaddle(int which, bool charged) { paddle_[which & 3] = charged; }

    // The sound: 31.4 kHz, two samples a line, the two channels' 4-bit levels.
    std::vector<uint8_t>& audio() { return audio_; }

    template <class Ar>
    void serialize(Ar& ar) {
        ar(clock_, line_, lastLines_, frameDone_, wsync_, vsync_, vblank_, nusiz_, colup_, colupf_, colubk_, ctrlpf_, refp_,
           pf_, grp_, grpOld_, enam_, enabl_, enablOld_, hm_, vdelp_, vdelbl_, resmp_, posP_, posM_, posBl_, collisions_,
           hmoveBlank_, latch_, fireLatched_);
        for (Channel& c : ch_)
            ar(c.audc, c.audf, c.audv, c.div, c.noise, c.pulse, c.clockEnable, c.noiseBit4, c.pulseHold, c.noiseFeedback, c.out);
    }

private:
    struct Channel {
        uint8_t audc = 0, audf = 0, audv = 0;
        uint8_t div = 0, noise = 0, pulse = 0;
        bool clockEnable = false, noiseBit4 = false, pulseHold = false, noiseFeedback = false;
        uint8_t out = 0;
        void phase0();
        void phase1();
    };

    bool playfield(int x) const;
    bool player(int i, int x) const;
    bool missile(int i, int x) const;
    bool ball(int x) const;
    void drawPixel(int x);
    void reposition(int16_t& pos, int visibleDelay, int blankPos);

    // Counting.
    int clock_ = 0, line_ = 0, lastLines_ = 262;
    bool frameDone_ = false;
    bool wsync_ = false;
    // Registers.
    bool vsync_ = false;
    uint8_t vblank_ = 0;
    uint8_t nusiz_[2] = {}, colup_[2] = {};
    uint8_t colupf_ = 0, colubk_ = 0, ctrlpf_ = 0;
    bool refp_[2] = {};
    uint8_t pf_[3] = {};
    uint8_t grp_[2] = {}, grpOld_[2] = {};
    bool enam_[2] = {}, enabl_ = false, enablOld_ = false;
    int8_t hm_[5] = {};  // P0, P1, M0, M1, BL
    bool vdelp_[2] = {}, vdelbl_ = false, resmp_[2] = {};
    int16_t posP_[2] = {}, posM_[2] = {}, posBl_ = 0;
    uint16_t collisions_ = 0;
    bool hmoveBlank_ = false;
    bool latch_ = false;           // VBLANK bit 6: the fire buttons latch
    bool fireLatched_[2] = {};
    bool fire_[2] = {};
    bool paddle_[4] = {};
    Channel ch_[2];
    std::vector<Pixel> pixels_;
    std::vector<uint8_t> blanked_;
    std::vector<uint8_t> audio_;
};

}  // namespace plumatari
