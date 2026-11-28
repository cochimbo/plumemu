#include "huc6260.h"

namespace plumpce {

uint8_t HuC6260::read(uint32_t address) {
    switch (address & 7) {
        case 4: return static_cast<uint8_t>(st_.colors[st_.address]);
        case 5: {
            const uint8_t v = static_cast<uint8_t>(0xFE | (st_.colors[st_.address] >> 8));
            st_.address = (st_.address + 1) & 0x1FF;
            return v;
        }
        default: return 0xFF;
    }
}

void HuC6260::write(uint32_t address, uint8_t value) {
    switch (address & 7) {
        case 0: st_.control = value; break;
        case 2: st_.address = static_cast<uint16_t>((st_.address & 0x100) | value); break;
        case 3: st_.address = static_cast<uint16_t>((st_.address & 0xFF) | ((value & 1) << 8)); break;
        case 4: st_.colors[st_.address] = static_cast<uint16_t>((st_.colors[st_.address] & 0x100) | value); break;
        case 5:
            st_.colors[st_.address] = static_cast<uint16_t>((st_.colors[st_.address] & 0xFF) | ((value & 1) << 8));
            st_.address = (st_.address + 1) & 0x1FF;
            break;
        default: break;
    }
}

int HuC6260::clocksPerDot() const {
    switch (st_.control & 3) {
        case 0: return 4;
        case 1: return 3;
        default: return 2;
    }
}

uint32_t HuC6260::rgb(int index) const {
    const uint16_t c = st_.colors[index & 0x1FF];
    auto expand = [](int v) { return static_cast<uint32_t>((v * 255 + 3) / 7); };
    uint32_t r = expand((c >> 3) & 7), g = expand((c >> 6) & 7), b = expand(c & 7);
    if (st_.control & 0x80) {
        const uint32_t y = (r * 30 + g * 59 + b * 11) / 100;
        r = g = b = y;
    }
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

}  // namespace plumpce
