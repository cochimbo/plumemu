// The TIA's picture, collisions and sound.
#include "tia.h"

#include <cstddef>

namespace plumatari {

namespace {

// Where the copies of a player (and its missile) start, by NUSIZ's low bits, and how wide
// each pixel of a player is.
struct Copies {
    int count;
    int offset[3];
    int width;
};
constexpr Copies kCopies[8] = {
    {1, {0, 0, 0}, 1},   {2, {0, 16, 0}, 1}, {2, {0, 32, 0}, 1}, {3, {0, 16, 32}, 1},
    {2, {0, 64, 0}, 1},  {1, {0, 0, 0}, 2},  {3, {0, 32, 64}, 1}, {1, {0, 0, 0}, 4},
};

int wrap(int v) { return ((v % Tia::kWidth) + Tia::kWidth) % Tia::kWidth; }

// The collision latches: two bits for each of the eight registers (bit 7, bit 6).
enum Collision : uint16_t {
    M0P1 = 1 << 0, M0P0 = 1 << 1, M1P0 = 1 << 2, M1P1 = 1 << 3, P0PF = 1 << 4, P0BL = 1 << 5, P1PF = 1 << 6,
    P1BL = 1 << 7, M0PF = 1 << 8, M0BL = 1 << 9, M1PF = 1 << 10, M1BL = 1 << 11, BLPF = 1 << 12, P0P1 = 1 << 14,
    M0M1 = 1 << 15
};

}  // namespace

Tia::Tia() : pixels_(static_cast<size_t>(kWidth) * kMaxLines, Pixel{0, Blank}), blanked_(kMaxLines, 1) {}

void Tia::reset() {
    clock_ = line_ = 0;
    frameDone_ = wsync_ = vsync_ = false;
    vblank_ = 0;
    for (int i = 0; i < 2; ++i) {
        nusiz_[i] = colup_[i] = grp_[i] = grpOld_[i] = 0;
        refp_[i] = enam_[i] = vdelp_[i] = resmp_[i] = fireLatched_[i] = false;
        posP_[i] = posM_[i] = 0;
        ch_[i] = Channel{};
    }
    colupf_ = colubk_ = ctrlpf_ = 0;
    pf_[0] = pf_[1] = pf_[2] = 0;
    enabl_ = enablOld_ = vdelbl_ = false;
    for (int8_t& h : hm_) h = 0;
    posBl_ = 0;
    collisions_ = 0;
    hmoveBlank_ = latch_ = false;
    audio_.clear();
}

void Tia::startFrame() {
    frameDone_ = false;
    lastLines_ = line_;
    line_ = 0;
}

uint8_t Tia::read(uint16_t address, uint8_t bus) const {
    const int r = address & 0x0F;
    uint8_t v = 0;
    if (r < 8) {
        v = static_cast<uint8_t>(((collisions_ >> (2 * r)) & 1) << 7 | ((collisions_ >> (2 * r + 1)) & 1) << 6);
    } else if (r < 12) {
        // A paddle's capacitor: charged (bit 7) unless VBLANK grounds it.
        v = !(vblank_ & 0x80) && paddle_[r - 8] ? 0x80 : 0;
    } else if (r < 14) {
        const int p = r - 12;
        const bool pressed = fire_[p] || (latch_ && fireLatched_[p]);
        v = pressed ? 0 : 0x80;
    }
    return static_cast<uint8_t>(v | (bus & 0x3F));
}

void Tia::reposition(int16_t& pos, int visibleDelay, int blankPos) {
    const int x = clock_ - kHBlank;
    pos = static_cast<int16_t>(x < 0 ? blankPos : wrap(x + visibleDelay));
}

void Tia::write(uint16_t address, uint8_t v) {
    switch (address & 0x3F) {
        case 0x00:  // VSYNC: switched on, a new frame starts
            if ((v & 0x02) && !vsync_) frameDone_ = true;
            vsync_ = (v & 0x02) != 0;
            break;
        case 0x01:
            vblank_ = v;
            latch_ = (v & 0x40) != 0;
            if (!latch_) fireLatched_[0] = fireLatched_[1] = false;
            break;
        case 0x02: wsync_ = true; break;
        case 0x03: clock_ = kLineClocks - 3; break;  // RSYNC: the line counter starts over
        case 0x04: nusiz_[0] = v; break;
        case 0x05: nusiz_[1] = v; break;
        case 0x06: colup_[0] = v; break;
        case 0x07: colup_[1] = v; break;
        case 0x08: colupf_ = v; break;
        case 0x09: colubk_ = v; break;
        case 0x0A: ctrlpf_ = v; break;
        case 0x0B: refp_[0] = (v & 0x08) != 0; break;
        case 0x0C: refp_[1] = (v & 0x08) != 0; break;
        case 0x0D: pf_[0] = v; break;
        case 0x0E: pf_[1] = v; break;
        case 0x0F: pf_[2] = v; break;
        case 0x10: reposition(posP_[0], 5, 3); break;
        case 0x11: reposition(posP_[1], 5, 3); break;
        case 0x12: reposition(posM_[0], 4, 2); break;
        case 0x13: reposition(posM_[1], 4, 2); break;
        case 0x14: reposition(posBl_, 4, 2); break;
        case 0x15: ch_[0].audc = v & 0x0F; break;
        case 0x16: ch_[1].audc = v & 0x0F; break;
        case 0x17: ch_[0].audf = v & 0x1F; break;
        case 0x18: ch_[1].audf = v & 0x1F; break;
        case 0x19: ch_[0].audv = v & 0x0F; break;
        case 0x1A: ch_[1].audv = v & 0x0F; break;
        case 0x1B:
            grp_[0] = v;
            grpOld_[1] = grp_[1];
            break;
        case 0x1C:
            grp_[1] = v;
            grpOld_[0] = grp_[0];
            enablOld_ = enabl_;
            break;
        case 0x1D: enam_[0] = (v & 0x02) != 0; break;
        case 0x1E: enam_[1] = (v & 0x02) != 0; break;
        case 0x1F: enabl_ = (v & 0x02) != 0; break;
        case 0x20: case 0x21: case 0x22: case 0x23: case 0x24:
            hm_[(address & 0x3F) - 0x20] = static_cast<int8_t>(static_cast<int8_t>(v) >> 4);
            break;
        case 0x25: vdelp_[0] = (v & 1) != 0; break;
        case 0x26: vdelp_[1] = (v & 1) != 0; break;
        case 0x27: vdelbl_ = (v & 1) != 0; break;
        case 0x28: case 0x29: {
            const int i = (address & 0x3F) - 0x28;
            resmp_[i] = (v & 0x02) != 0;
            if (resmp_[i]) {
                // The missile goes to the middle of its player.
                const int w = kCopies[nusiz_[i] & 7].width;
                posM_[i] = static_cast<int16_t>(wrap(posP_[i] + 4 * w));
            }
            break;
        }
        case 0x2A: {  // HMOVE: each object moves by its HMxx, left for positive values
            int16_t* pos[5] = {&posP_[0], &posP_[1], &posM_[0], &posM_[1], &posBl_};
            for (int i = 0; i < 5; ++i) *pos[i] = static_cast<int16_t>(wrap(*pos[i] - hm_[i]));
            // Done in the horizontal blank, it blanks the line's first eight pixels.
            if (clock_ < kHBlank) hmoveBlank_ = true;
            break;
        }
        case 0x2B:
            for (int8_t& h : hm_) h = 0;
            break;
        case 0x2C: collisions_ = 0; break;
        default: break;
    }
}

bool Tia::playfield(int x) const {
    int i = x / 4;
    if (i >= 20) {
        i -= 20;
        if (ctrlpf_ & 0x01) i = 19 - i;
    }
    if (i < 4) return (pf_[0] >> (4 + i)) & 1;
    if (i < 12) return (pf_[1] >> (11 - i)) & 1;
    return (pf_[2] >> (i - 12)) & 1;
}

bool Tia::player(int i, int x) const {
    const uint8_t g = vdelp_[i] ? grpOld_[i] : grp_[i];
    if (!g) return false;
    const Copies& c = kCopies[nusiz_[i] & 7];
    // A stretched player starts a pixel later.
    const int start = posP_[i] + (c.width > 1 ? 1 : 0);
    for (int k = 0; k < c.count; ++k) {
        const int rel = wrap(x - start - c.offset[k]);
        if (rel < 8 * c.width) {
            const int bit = rel / c.width;
            return refp_[i] ? (g >> bit) & 1 : (g >> (7 - bit)) & 1;
        }
    }
    return false;
}

bool Tia::missile(int i, int x) const {
    if (!enam_[i] || resmp_[i]) return false;
    const uint8_t n = nusiz_[i];
    const Copies& c = kCopies[n & 7];
    const int width = 1 << ((n >> 4) & 3);
    const int count = c.width > 1 ? 1 : c.count;
    for (int k = 0; k < count; ++k)
        if (wrap(x - posM_[i] - c.offset[k]) < width) return true;
    return false;
}

bool Tia::ball(int x) const {
    if (!(vdelbl_ ? enablOld_ : enabl_)) return false;
    return wrap(x - posBl_) < (1 << ((ctrlpf_ >> 4) & 3));
}

void Tia::drawPixel(int x) {
    const bool pf = playfield(x), bl = ball(x);
    const bool p0 = player(0, x), p1 = player(1, x), m0 = missile(0, x), m1 = missile(1, x);
    uint16_t c = 0;
    if (m0 && p1) c |= M0P1;
    if (m0 && p0) c |= M0P0;
    if (m1 && p0) c |= M1P0;
    if (m1 && p1) c |= M1P1;
    if (p0 && pf) c |= P0PF;
    if (p0 && bl) c |= P0BL;
    if (p1 && pf) c |= P1PF;
    if (p1 && bl) c |= P1BL;
    if (m0 && pf) c |= M0PF;
    if (m0 && bl) c |= M0BL;
    if (m1 && pf) c |= M1PF;
    if (m1 && bl) c |= M1BL;
    if (bl && pf) c |= BLPF;
    if (p0 && p1) c |= P0P1;
    if (m0 && m1) c |= M0M1;
    collisions_ |= c;
    if (line_ >= kMaxLines) return;
    Pixel& out = pixels_[static_cast<size_t>(line_) * kWidth + static_cast<size_t>(x)];
    if ((vblank_ & 0x02) || (hmoveBlank_ && x < 8)) {
        out = Pixel{0, Blank};
        return;
    }
    // The playfield's colour: in score mode each half takes its player's.
    const bool score = (ctrlpf_ & 0x02) && !(ctrlpf_ & 0x04);
    const uint8_t pfColor = score ? colup_[x < 80 ? 0 : 1] : colupf_;
    const bool pfFront = (ctrlpf_ & 0x04) != 0;
    if (pfFront && (pf || bl)) out = pf ? Pixel{pfColor, Playfield} : Pixel{colupf_, Ball};
    else if (p0) out = Pixel{colup_[0], Player0};
    else if (m0) out = Pixel{colup_[0], Missile0};
    else if (p1) out = Pixel{colup_[1], Player1};
    else if (m1) out = Pixel{colup_[1], Missile1};
    else if (pf) out = Pixel{pfColor, Playfield};
    else if (bl) out = Pixel{colupf_, Ball};
    else out = Pixel{colubk_, Background};
}

void Tia::tick() {
    if (clock_ >= kHBlank) drawPixel(clock_ - kHBlank);
    // The sound: its two phases twice a line, a sample after each second phase.
    switch (clock_) {
        case 9: case 81:
            ch_[0].phase0();
            ch_[1].phase0();
            break;
        case 37: case 149:
            ch_[0].phase1();
            ch_[1].phase1();
            audio_.push_back(static_cast<uint8_t>(ch_[0].out | ch_[1].out << 4));
            break;
        default: break;
    }
    if (latch_) {
        if (fire_[0]) fireLatched_[0] = true;
        if (fire_[1]) fireLatched_[1] = true;
    }
    if (++clock_ == kLineClocks) {
        clock_ = 0;
        if (line_ < kMaxLines) blanked_[static_cast<size_t>(line_)] = (vblank_ & 0x02) ? 1 : 0;
        ++line_;
        hmoveBlank_ = false;
        wsync_ = false;
        if (line_ >= kMaxLines) frameDone_ = true;
    }
}

// The channels, as the TIA's counters run them: a divider by AUDF + 1, a 5-bit noise
// counter and a 4-bit pulse counter that AUDC wires in its sixteen ways.
void Tia::Channel::phase0() {
    if (clockEnable) {
        noiseBit4 = noise & 0x01;
        switch (audc & 0x03) {
            case 0x00: case 0x01: pulseHold = false; break;
            case 0x02: pulseHold = (noise & 0x1E) != 0x02; break;
            case 0x03: pulseHold = !noiseBit4; break;
        }
        switch (audc & 0x03) {
            case 0x00:
                noiseFeedback = ((pulse ^ noise) & 0x01) || !(noise || pulse != 0x0A) || !(audc & 0x0C);
                break;
            default: noiseFeedback = ((noise & 0x04 ? 1 : 0) ^ (noise & 0x01)) || noise == 0; break;
        }
    }
    clockEnable = div == audf;
    if (div == audf || div == 0x1F) div = 0;
    else ++div;
}

void Tia::Channel::phase1() {
    if (clockEnable) {
        bool pulseFeedback = false;
        switch (audc >> 2) {
            case 0x00: pulseFeedback = ((pulse & 0x02 ? 1 : 0) ^ (pulse & 0x01)) && pulse != 0x0A && (audc & 0x03); break;
            case 0x01: pulseFeedback = !(pulse & 0x08); break;
            case 0x02: pulseFeedback = !noiseBit4; break;
            case 0x03: pulseFeedback = !((pulse & 0x02) || !(pulse & 0x0E)); break;
        }
        noise = static_cast<uint8_t>(noise >> 1);
        if (noiseFeedback) noise |= 0x10;
        if (!pulseHold) {
            pulse = static_cast<uint8_t>(~(pulse >> 1) & 0x07);
            if (pulseFeedback) pulse |= 0x08;
        }
    }
    out = static_cast<uint8_t>((pulse & 0x01) * audv);
}

}  // namespace plumatari
