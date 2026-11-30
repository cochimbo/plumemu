#include "scc.h"

#include <cstddef>

using std::size_t;

namespace plummsx {

void Scc::reset() {
    for (auto& w : wave_) w.fill(0);
    freq_.fill(0);
    volume_.fill(0);
    enable_ = 0;
    count_.fill(0);
    pos_.fill(0);
    out_ = 0;
}

uint8_t Scc::read(int offset) const {
    offset &= 0xFF;
    if (offset < 0x80) return static_cast<uint8_t>(wave_[static_cast<size_t>(offset >> 5)][static_cast<size_t>(offset & 31)]);
    if (offset >= 0xA0 && offset < 0xC0) return static_cast<uint8_t>(wave_[4][static_cast<size_t>(offset & 31)]);
    return 0xFF;
}

void Scc::write(int offset, uint8_t value) {
    offset &= 0xFF;
    if (offset < 0x80) {
        const size_t ch = static_cast<size_t>(offset >> 5);
        wave_[ch][static_cast<size_t>(offset & 31)] = static_cast<int8_t>(value);
        if (ch == 3) wave_[4][static_cast<size_t>(offset & 31)] = static_cast<int8_t>(value);
        return;
    }
    if (offset >= 0xA0) return;
    const int r = offset & 0x0F;
    if (r < 10) {
        const size_t ch = static_cast<size_t>(r >> 1);
        if (r & 1) freq_[ch] = static_cast<uint16_t>((freq_[ch] & 0xFF) | (value & 0x0F) << 8);
        else freq_[ch] = static_cast<uint16_t>((freq_[ch] & 0xF00) | value);
    } else if (r < 15) {
        volume_[static_cast<size_t>(r - 10)] = value & 15;
    } else {
        enable_ = value & 0x1F;
    }
}

void Scc::run(int cycles) {
    int out = 0;
    for (size_t ch = 0; ch < 5; ++ch) {
        const int period = freq_[ch] + 1;
        if (freq_[ch] < 9) continue;  // too high to be heard: silent
        count_[ch] += cycles;
        while (count_[ch] >= period) {
            count_[ch] -= period;
            pos_[ch] = (pos_[ch] + 1) & 31;
        }
        if (enable_ & (1 << ch)) out += wave_[ch][pos_[ch]] * volume_[ch] * 4;
    }
    out_ = out;
}

}  // namespace plummsx
