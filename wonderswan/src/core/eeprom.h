// The serial EEPROMs of the WonderSwan (93LC46 to 93LC86): the console's own, with the
// owner's name and settings (128 bytes on a WonderSwan, 2 KB on the Color), and the one some
// cartridges save in. The console reaches them through five ports: the data word, the
// command word (start bit, opcode and address) and a control port that runs the command.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace plumws {

class Eeprom {
public:
    // `bytes`: 128, 1024 or 2048 (0: none).
    explicit Eeprom(size_t bytes = 0) { setSize(bytes); }
    void setSize(size_t bytes);
    size_t size() const { return data_.size(); }
    bool present() const { return !data_.empty(); }
    // Written since clearChanged(): the battery save is due.
    bool changed() const { return changed_; }
    void clearChanged() { changed_ = false; }

    // The five ports, from the first (the data's low byte): 0-1 data, 2-3 command, 4 control.
    uint8_t read(int port) const;
    void write(int port, uint8_t value);

    // What it holds, little-endian words; the battery save.
    std::vector<uint8_t>& data() { return data_; }
    const std::vector<uint8_t>& data() const { return data_; }

    template <class Ar>
    void serialize(Ar& ar) {
        ar(data_, dataWord_, command_, status_, writable_);
    }

private:
    int addressBits() const;
    uint16_t word(int a) const { return static_cast<uint16_t>(data_[a * 2] | (data_[a * 2 + 1] << 8)); }
    void setWord(int a, uint16_t v) {
        data_[a * 2] = static_cast<uint8_t>(v);
        data_[a * 2 + 1] = static_cast<uint8_t>(v >> 8);
        changed_ = true;
    }

    std::vector<uint8_t> data_;
    uint16_t dataWord_ = 0;
    uint16_t command_ = 0;
    uint8_t status_ = 0x03;  // bit 0 read done, bit 1 ready
    uint8_t writable_ = 0;   // after EWEN, until EWDS
    bool changed_ = false;
};

}  // namespace plumws
