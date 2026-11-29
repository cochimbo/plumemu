#include "gba_cart.h"

#include <algorithm>
#include <cstring>
#include <ctime>

namespace plumnin::gba {

namespace {

bool contains(const std::vector<uint8_t>& rom, const char* text) {
    const size_t n = std::strlen(text);
    if (rom.size() < n) return false;
    // The libraries' names sit at word boundaries.
    for (size_t i = 0; i + n <= rom.size(); i += 4)
        if (rom[i] == static_cast<uint8_t>(text[0]) && std::memcmp(&rom[i], text, n) == 0) return true;
    return false;
}

uint8_t bcd(int v) { return static_cast<uint8_t>((v / 10) << 4 | (v % 10)); }

uint8_t reverseBits(uint8_t b) {
    uint8_t r = 0;
    for (int i = 0; i < 8; ++i) r = static_cast<uint8_t>(r | ((b >> i) & 1) << (7 - i));
    return r;
}

}  // namespace

void Cartridge::load(std::vector<uint8_t> rom) {
    rom_ = std::move(rom);
    type_ = SaveType::None;
    if (contains(rom_, "EEPROM_V")) type_ = SaveType::Eeprom;
    else if (contains(rom_, "FLASH1M_V")) type_ = SaveType::Flash128;
    else if (contains(rom_, "FLASH512_V") || contains(rom_, "FLASH_V")) type_ = SaveType::Flash64;
    else if (contains(rom_, "SRAM_V") || contains(rom_, "SRAM_F_V")) type_ = SaveType::Sram;
    rtc_ = contains(rom_, "SIIRTC_V");
    switch (type_) {
        case SaveType::Sram: save_.assign(0x8000, 0xFF); break;
        case SaveType::Flash64: save_.assign(0x10000, 0xFF); break;
        case SaveType::Flash128: save_.assign(0x20000, 0xFF); break;
        case SaveType::Eeprom: save_.assign(0x2000, 0xFF); break;
        default: save_.clear(); break;
    }
    eepromSized_ = false;
    eepromLarge_ = true;
    saveChanged_ = false;
    reset();
}

void Cartridge::reset() {
    flashState_ = flashBank_ = 0;
    flashId_ = false;
    eepromBits_ = 0;
    eepromCount_ = eepromAddress_ = 0;
    eepromOut_ = 0;
    eepromOutBits_ = 0;
    eepromReading_ = false;
    gpioData_ = gpioDir_ = 0;
    gpioReadable_ = false;
    rtcState_ = 0;
    rtcBits_ = 0;
    rtcBitCount_ = 0;
    rtcCommand_ = 0;
    rtcOut_.clear();
    rtcOutBits_ = 0;
    rtcControl_ = 0x40;
    rtcSck_ = rtcCs_ = rtcSio_ = false;
}

std::string Cartridge::title() const {
    std::string t;
    for (size_t i = 0xA0; i < 0xAC && i < rom_.size() && rom_[i]; ++i)
        if (rom_[i] >= 0x20 && rom_[i] < 0x7F) t += static_cast<char>(rom_[i]);
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return t;
}

void Cartridge::loadSaveData(const std::vector<uint8_t>& data) {
    if (type_ == SaveType::None || data.empty()) return;
    if (type_ == SaveType::Eeprom) {
        // A 512-byte save is the small EEPROM's.
        if (data.size() <= 0x200) {
            eepromLarge_ = false;
            eepromSized_ = true;
            save_.assign(0x200, 0xFF);
        }
    }
    // A 128 KB save of a game that said 64 KB: the bigger chip.
    if (type_ == SaveType::Flash64 && data.size() == 0x20000) {
        type_ = SaveType::Flash128;
        save_.assign(0x20000, 0xFF);
    }
    std::copy(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(std::min(data.size(), save_.size())), save_.begin());
}

uint8_t Cartridge::readSave(uint32_t offset) {
    offset &= 0xFFFF;
    if (type_ == SaveType::Sram) return save_[offset & 0x7FFF];
    if (type_ == SaveType::Flash64 || type_ == SaveType::Flash128) {
        if (flashId_ && offset < 2) {
            // Sanyo's 128 KB chip, Panasonic's 64 KB one.
            if (type_ == SaveType::Flash128) return offset == 0 ? 0x62 : 0x13;
            return offset == 0 ? 0x32 : 0x1B;
        }
        return save_[(static_cast<size_t>(flashBank_) << 16 | offset) % save_.size()];
    }
    return 0xFF;
}

void Cartridge::writeSave(uint32_t offset, uint8_t value) {
    offset &= 0xFFFF;
    if (type_ == SaveType::Sram) {
        save_[offset & 0x7FFF] = value;
        saveChanged_ = true;
        return;
    }
    if (type_ != SaveType::Flash64 && type_ != SaveType::Flash128) return;
    const size_t bank = static_cast<size_t>(flashBank_) << 16;
    switch (flashState_) {
        case 0:
        case 3:
            if (offset == 0x5555 && value == 0xAA) flashState_ = flashState_ == 0 ? 1 : 4;
            else if (value == 0xF0) flashState_ = 0, flashId_ = false;
            break;
        case 1:
        case 4:
            if (offset == 0x2AAA && value == 0x55) flashState_ = flashState_ == 1 ? 2 : 5;
            else flashState_ = 0;
            break;
        case 2:
            flashState_ = 0;
            if (offset != 0x5555) break;
            switch (value) {
                case 0x90: flashId_ = true; break;
                case 0xF0: flashId_ = false; break;
                case 0x80: flashState_ = 3; break;
                case 0xA0: flashState_ = 6; break;
                case 0xB0:
                    if (type_ == SaveType::Flash128) flashState_ = 7;
                    break;
                default: break;
            }
            break;
        case 5:
            flashState_ = 0;
            if (offset == 0x5555 && value == 0x10) {
                std::fill(save_.begin(), save_.end(), 0xFF);
                saveChanged_ = true;
            } else if (value == 0x30) {
                const size_t at = (bank | (offset & 0xF000)) % save_.size();
                std::fill(save_.begin() + static_cast<std::ptrdiff_t>(at), save_.begin() + static_cast<std::ptrdiff_t>(at + 0x1000), 0xFF);
                saveChanged_ = true;
            }
            break;
        case 6:
            save_[(bank | offset) % save_.size()] = value;
            saveChanged_ = true;
            flashState_ = 0;
            break;
        case 7:
            if (offset == 0) flashBank_ = value & 1;
            flashState_ = 0;
            break;
        default: flashState_ = 0; break;
    }
}

void Cartridge::eepromDmaHint(uint32_t count) {
    if (eepromSized_) return;
    if (count == 9 || count == 73) eepromLarge_ = false;
    else if (count == 17 || count == 81) eepromLarge_ = true;
    else return;
    eepromSized_ = true;
    save_.resize(eepromLarge_ ? 0x2000 : 0x200, 0xFF);
}

uint16_t Cartridge::readEeprom() {
    if (!eepromReading_) return 1;  // ready
    const int i = eepromOutBits_++;
    if (eepromOutBits_ >= 68) eepromReading_ = false;
    if (i < 4) return 0;
    return static_cast<uint16_t>((eepromOut_ >> (63 - (i - 4))) & 1);
}

void Cartridge::writeEeprom(uint16_t value) {
    if (type_ != SaveType::Eeprom) return;
    const uint32_t addressBits = eepromLarge_ ? 14 : 6;
    eepromBits_ = eepromBits_ << 1 | (value & 1);
    ++eepromCount_;
    auto restart = [&] {
        eepromBits_ = 0;
        eepromCount_ = 0;
    };
    if (eepromCount_ == 2) {
        // 11: a read, 10: a write; anything else is no request.
        eepromKind_ = static_cast<uint8_t>(eepromBits_ & 3);
        if (eepromKind_ < 2) restart();
        else eepromBits_ = 0;
        return;
    }
    if (eepromCount_ == 2 + addressBits) {
        eepromAddress_ = static_cast<uint32_t>(eepromBits_) & 0x3FF;
        eepromBits_ = 0;
        return;
    }
    if (eepromKind_ == 3 && eepromCount_ == 3 + addressBits) {
        uint64_t data = 0;
        for (uint32_t i = 0; i < 8; ++i) data = data << 8 | save_[(eepromAddress_ * 8 + i) % save_.size()];
        eepromOut_ = data;
        eepromOutBits_ = 0;
        eepromReading_ = true;
        restart();
    } else if (eepromKind_ == 2 && eepromCount_ == 2 + addressBits + 64) {
        for (uint32_t i = 0; i < 8; ++i)
            save_[(eepromAddress_ * 8 + i) % save_.size()] = static_cast<uint8_t>(eepromBits_ >> (56 - 8 * i));
        saveChanged_ = true;
        eepromReading_ = false;
    } else if (eepromKind_ == 2 && eepromCount_ >= 3 + addressBits + 64) {
        restart();
    }
}

void Cartridge::writeRom16(uint32_t offset, uint16_t value) {
    if (!rtc_) return;
    switch (offset) {
        case 0xC4:
            gpioData_ = static_cast<uint8_t>(value & 15);
            rtcPins(static_cast<uint8_t>((gpioData_ & gpioDir_) | ((rtcSio_ ? 2 : 0) & ~gpioDir_)));
            break;
        case 0xC6: gpioDir_ = static_cast<uint8_t>(value & 15); break;
        case 0xC8: gpioReadable_ = value & 1; break;
        default: break;
    }
}

uint16_t Cartridge::gpioRead(uint32_t offset) const {
    switch (offset) {
        case 0xC4: return static_cast<uint16_t>((gpioData_ & gpioDir_) | ((rtcSio_ ? 2 : 0) & ~gpioDir_));
        case 0xC6: return gpioDir_;
        default: return gpioReadable_ ? 1 : 0;
    }
}

void Cartridge::rtcTime(uint8_t out[7]) const {
    const std::time_t t = static_cast<std::time_t>(clockBase_ + static_cast<int64_t>(clockCycles_ / 16777216));
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    int hour = tm.tm_hour;
    uint8_t hourByte;
    if (rtcControl_ & 0x40) {
        hourByte = bcd(hour);
    } else {
        hourByte = static_cast<uint8_t>(bcd(hour % 12) | (hour >= 12 ? 0x80 : 0));
    }
    out[0] = bcd(tm.tm_year % 100);
    out[1] = bcd(tm.tm_mon + 1);
    out[2] = bcd(tm.tm_mday);
    out[3] = bcd(tm.tm_wday);
    out[4] = hourByte;
    out[5] = bcd(tm.tm_min);
    out[6] = bcd(tm.tm_sec);
}

void Cartridge::rtcByte(uint8_t b) {
    if (rtcState_ == 0) {
        if ((b & 0x0F) != 0x06) {
            if ((b >> 4) != 0x06) return;
            b = reverseBits(b);
        }
        rtcCommand_ = static_cast<uint8_t>(b >> 4 & 7);
        const bool read = b & 0x80;
        rtcOut_.clear();
        rtcOutBits_ = 0;
        uint8_t t[7];
        switch (rtcCommand_) {
            case 0:  // reset
                rtcControl_ = 0;
                return;
            case 2:
                if (read) {
                    rtcTime(t);
                    rtcOut_.assign(t, t + 7);
                }
                break;
            case 4:
                if (read) rtcOut_.push_back(rtcControl_);
                break;
            case 6:
                if (read) {
                    rtcTime(t);
                    rtcOut_.assign(t + 4, t + 7);
                }
                break;
            default: return;
        }
        rtcState_ = read ? 2 : 1;
        return;
    }
    if (rtcState_ == 1) {
        if (rtcCommand_ == 4) rtcControl_ = b;
        // The time the game sets is not kept: the computer's goes on.
    }
}

void Cartridge::rtcPins(uint8_t pins) {
    const bool sck = pins & 1, sio = pins & 2, cs = pins & 4;
    if (!cs) {
        rtcCs_ = false;
        rtcState_ = 0;
        rtcBits_ = 0;
        rtcBitCount_ = 0;
        rtcSck_ = sck;
        return;
    }
    if (!rtcCs_) {
        rtcCs_ = true;
        rtcState_ = 0;
        rtcBits_ = 0;
        rtcBitCount_ = 0;
    }
    if (!rtcSck_ && sck) {
        if (rtcState_ == 2) {
            const size_t byte = static_cast<size_t>(rtcOutBits_ / 8);
            rtcSio_ = byte < rtcOut_.size() && ((rtcOut_[byte] >> (rtcOutBits_ % 8)) & 1);
            ++rtcOutBits_;
        } else {
            rtcBits_ |= static_cast<uint32_t>(sio) << rtcBitCount_;
            if (++rtcBitCount_ == 8) {
                rtcByte(static_cast<uint8_t>(rtcBits_));
                rtcBits_ = 0;
                rtcBitCount_ = 0;
            }
        }
    }
    rtcSck_ = sck;
}

}  // namespace plumnin::gba
