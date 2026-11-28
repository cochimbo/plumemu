// The HuC6260 (VCE): the PC Engine's colour encoder. It holds the 512 colours (256 for
// the background's sixteen palettes, 256 for the sprites'), the dot clock the VDC's
// pixels come out at, and the frame's line count. At 0x1FE400-0x1FE7FF (mirrored every
// 8 bytes).
#pragma once

#include <cstdint>

namespace plumpce {

class HuC6260 {
public:
    static constexpr int kColors = 512;

    struct State {
        uint16_t colors[kColors] = {};  // 9 bits: GGGRRRBBB
        uint16_t address = 0;           // the colour table address (9 bits)
        uint8_t control = 0;            // bits 0-1 the dot clock, bit 2 263 lines, bit 7 monochrome
    };

    template <class Ar>
    void serialize(Ar& ar) {
        ar(st_.colors, st_.address, st_.control);
    }
    void reset() { st_ = State{}; }
    uint8_t read(uint32_t address);
    void write(uint32_t address, uint8_t value);

    // Master clocks per pixel: 4 (5.37 MHz), 3 (7.16 MHz) or 2 (10.74 MHz).
    int clocksPerDot() const;
    int linesPerFrame() const { return (st_.control & 0x04) ? 263 : 262; }
    // A colour as 0xFFRRGGBB.
    uint32_t rgb(int index) const;

    State& state() { return st_; }
    const State& state() const { return st_; }

private:
    State st_;
};

}  // namespace plumpce
