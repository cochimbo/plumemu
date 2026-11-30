// Konami's SCC, the sound chip inside their bigger cartridges: five channels each playing
// a waveform of 32 signed samples (the fourth and fifth share theirs), 12-bit frequencies
// and 16 steps of loudness.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace plummsx {

class Scc {
public:
    void reset();
    // Its registers at 0x9800-0x98FF of the cartridge (offset 0-0xFF).
    uint8_t read(int offset) const;
    void write(int offset, uint8_t value);
    void run(int cycles);
    int output() const { return out_; }

    template <class Ar>
    void state(Ar& ar) {
        ar(wave_, freq_, volume_, enable_, count_, pos_);
    }

private:
    std::array<std::array<int8_t, 32>, 5> wave_{};
    std::array<uint16_t, 5> freq_{};
    std::array<uint8_t, 5> volume_{};
    uint8_t enable_ = 0;
    std::array<int32_t, 5> count_{};
    std::array<uint8_t, 5> pos_{};
    int out_ = 0;
};

}  // namespace plummsx
