// The EEPROM's commands.
#include "eeprom.h"

#include <cstddef>

namespace plumws {

void Eeprom::setSize(size_t bytes) {
    data_.assign(bytes, 0xFF);
    dataWord_ = 0;
    command_ = 0;
    status_ = 0x03;
    writable_ = 0;
}

int Eeprom::addressBits() const {
    // 64 words take 6 bits of address, 512 take 9, 1024 take 10.
    int bits = 0;
    while ((static_cast<size_t>(1) << bits) < data_.size() / 2) ++bits;
    return bits < 6 ? 6 : bits;
}

uint8_t Eeprom::read(int port) const {
    switch (port) {
        case 0: return static_cast<uint8_t>(dataWord_);
        case 1: return static_cast<uint8_t>(dataWord_ >> 8);
        case 2: return static_cast<uint8_t>(command_);
        case 3: return static_cast<uint8_t>(command_ >> 8);
        default: return present() ? status_ : 0;
    }
}

void Eeprom::write(int port, uint8_t value) {
    switch (port) {
        case 0: dataWord_ = static_cast<uint16_t>((dataWord_ & 0xFF00) | value); return;
        case 1: dataWord_ = static_cast<uint16_t>((dataWord_ & 0x00FF) | (value << 8)); return;
        case 2: command_ = static_cast<uint16_t>((command_ & 0xFF00) | value); return;
        case 3: command_ = static_cast<uint16_t>((command_ & 0x00FF) | (value << 8)); return;
        default: break;
    }
    if (!present()) return;
    const int bits = addressBits();
    const int words = static_cast<int>(data_.size() / 2);
    const int opcode = (command_ >> bits) & 3;
    const int address = command_ & ((1 << bits) - 1);
    const int at = address % words;
    if (value & 0x10) {  // read
        if (opcode == 2) dataWord_ = word(at);
        status_ = 0x03;
    } else if (value & 0x20) {  // write
        if (opcode == 1 && writable_) setWord(at, dataWord_);
        status_ = 0x03;
    } else if (value & 0x40) {  // the others: erase, and those of opcode 0 by their top address bits
        if (opcode == 3) {
            if (writable_) setWord(at, 0xFFFF);
        } else if (opcode == 0) {
            switch ((address >> (bits - 2)) & 3) {
                case 0: writable_ = 0; break;  // EWDS
                case 1:                       // WRAL
                    if (writable_)
                        for (int i = 0; i < words; ++i) setWord(i, dataWord_);
                    break;
                case 2:  // ERAL
                    if (writable_)
                        for (int i = 0; i < words; ++i) setWord(i, 0xFFFF);
                    break;
                default: writable_ = 1; break;  // EWEN
            }
        }
        status_ = 0x03;
    }
}

}  // namespace plumws
