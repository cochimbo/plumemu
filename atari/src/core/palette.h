// The colours of Atari's consoles: the TIA's 128 (a COLUxx value's top seven bits: the hue in
// the top four, the luminance in the next three) on an NTSC set and a PAL one. The 7800's
// MARIA has the same hues with sixteen luminances, the odd ones between these.
#pragma once

#include <cstdint>

namespace plumatari {

extern const uint32_t kNtscPalette[128];
extern const uint32_t kPalPalette[128];

// A MARIA colour (hue in the top four bits, luminance in the low four), as RGB.
inline uint32_t mariaColor(uint8_t c, bool pal) {
    const uint32_t* t = pal ? kPalPalette : kNtscPalette;
    const int i = c >> 1;
    if (!(c & 1) || (i & 7) == 7) return t[i];
    const uint32_t a = t[i], b = t[i + 1];
    return ((((a >> 16) & 0xFF) + ((b >> 16) & 0xFF)) / 2) << 16 | ((((a >> 8) & 0xFF) + ((b >> 8) & 0xFF)) / 2) << 8 |
           (((a & 0xFF) + (b & 0xFF)) / 2);
}

}  // namespace plumatari
