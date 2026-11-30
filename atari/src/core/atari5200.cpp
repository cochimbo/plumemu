// The 5200's bus, ANTIC, the GTIA, the POKEY's keypads, pots and interrupts, the frames and
// the sound.
#include "atari5200.h"

#include <algorithm>
#include <cstring>

#include "core/i18n.h"
#include "miniz.h"
#include "palette.h"

namespace plumatari {

namespace {

// Where in a line things happen: the interrupts (ANTIC's NMI), the line drawn (after the
// colours a display list interrupt or a WSYNC changes for it), WSYNC's end.
constexpr int kNmiCycle = 8, kDrawCycle = 26, kWsyncEnd = 105;
// The first line of the vertical blank: its interrupt, and the frame's end.
constexpr int kVblankLine = 248;
// The analogue sticks' pots at their ends and centre.
constexpr uint8_t kPotLow = 6, kPotCentre = 114, kPotHigh = 222;

// The modes' scanlines, and their colour clocks a byte (0 for the blank and jump instructions).
constexpr int kModeLines[16] = {1, 1, 8, 10, 8, 16, 8, 16, 8, 4, 4, 2, 1, 2, 1, 1};
constexpr int kClocksPerByte[16] = {0, 0, 4, 4, 4, 4, 8, 8, 16, 16, 8, 8, 8, 4, 4, 4};
constexpr bool charMode(int mode) { return mode >= 2 && mode <= 7; }
constexpr bool hiresMode(int mode) { return mode == 2 || mode == 3 || mode == 15; }

// The playfield's widths (DMACTL's low bits: none, narrow, normal, wide), in colour clocks,
// and where each starts.
constexpr int kWidthClocks[4] = {0, 128, 160, 192};
constexpr int kWidthStart[4] = {0, 64, 48, 32};

// The keypad's keys, as plum::PadState holds them, and their KBCODE values.
enum Key { kKey0, kKey1, kKey2, kKey3, kKeyStar, kKeyHash, kKeyStart, kKeyPause, kKeyReset };
// The index (KBCODE >> 1 & 15) of each, as the BIOS's table turns it back into a key.
constexpr uint8_t kKeyIndex[9] = {0x2, 0xF, 0xE, 0xD, 0x3, 0x1, 0xC, 0x8, 0x4};

}  // namespace

const Atari5200::StateFormat Atari5200::kStateFormat{0x30354C50 /* "PL50" */, 1, 1u << 20, 0};

Atari5200::Atari5200() : frame_(std::make_unique<plum::VideoFrame>()) {}

bool Atari5200::loadRom(std::vector<uint8_t> data, std::string* error) {
    const size_t n = data.size();
    if (n != 0x1000 && n != 0x2000 && n != 0x4000 && n != 0x8000) {
        if (error) *error = plum::tr("un cartucho de Atari 5200 tiene 4, 8, 16 o 32 KB");
        return false;
    }
    romCrc_ = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
    rom_ = std::move(data);
    // A 16K cartridge with two chips: the first at 4000-7FFF, the second at 8000-BFFF, each
    // twice. Its code jumps to the first's addresses (or starts there); a one-chip one's never.
    twoChips_ = false;
    if (n == 0x4000) {
        const int start = rom_[n - 1] << 8 | rom_[n - 2];
        int low = 0, high = 0;
        for (size_t i = 0; i + 2 < n; ++i)
            if (rom_[i] == 0x20 || rom_[i] == 0x4C) {
                const uint8_t h = rom_[i + 2];
                if (h >= 0x40 && h < 0x80) ++low;
                else if (h >= 0x80 && h < 0xC0) ++high;
            }
        twoChips_ = (start >= 0x4000 && start < 0x8000) || low > high;
    }
    buildMap();
    powerCycle();
    return true;
}

void Atari5200::buildMap() {
    const size_t n = rom_.size();
    for (size_t a = 0; a < map_.size(); ++a) {
        if (twoChips_) map_[a] = rom_[(a < 0x4000 ? 0 : 0x2000) + (a & 0x1FFF)];
        else map_[a] = rom_[a % n];
    }
}

bool Atari5200::setBios(std::vector<uint8_t> bios, std::string* error) {
    if (!bios.empty() && bios.size() != kBiosSize) {
        if (error) *error = plum::tr("la BIOS de la Atari 5200 tiene 2 KB");
        return false;
    }
    bios_ = std::move(bios);
    return true;
}

std::string Atari5200::title() const {
    if (rom_.empty()) return {};
    std::string t;
    for (int i = 0; i < 20; ++i) {
        const uint8_t c = map_[0xBFE8 - 0x4000 + i] & 0x3F;
        const char ch = static_cast<char>(c + 0x20);
        // Letters, digits, spaces and a few signs; anything else is code, not a title.
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ' || ch == '.' || ch == '-' || ch == '\'' ||
              ch == '!' || ch == ':' || ch == '&' || ch == ','))
            return {};
        t += ch;
    }
    while (!t.empty() && t.back() == ' ') t.pop_back();
    size_t first = t.find_first_not_of(' ');
    return first == std::string::npos ? std::string() : t.substr(first);
}

void Atari5200::reset() {
    pokey_.reset();
    dmactl_ = chactl_ = hscrol_ = vscrol_ = pmbase_ = chbase_ = nmien_ = 0;
    nmist_ = 0x1F;
    dlist_ = memScan_ = 0;
    ir_ = 0;
    row_ = lastRow_ = 0;
    newModeLine_ = true;
    vscrollOn_ = waitVbl_ = dliPending_ = wsync_ = false;
    lineBytes_ = 0;
    stolen_.fill(false);
    std::memset(hposp_, 0, sizeof hposp_);
    std::memset(hposm_, 0, sizeof hposm_);
    std::memset(sizep_, 0, sizeof sizep_);
    std::memset(grafp_, 0, sizeof grafp_);
    std::memset(colpm_, 0, sizeof colpm_);
    std::memset(colpf_, 0, sizeof colpf_);
    sizem_ = grafm_ = colbk_ = prior_ = vdelay_ = gractl_ = consol_ = 0;
    std::memset(mpf_, 0, sizeof mpf_);
    std::memset(ppf_, 0, sizeof ppf_);
    std::memset(mpl_, 0, sizeof mpl_);
    std::memset(ppl_, 0, sizeof ppl_);
    trigLatch_ = 0x0F;
    irqen_ = skctl_ = 0;
    irqst_ = kbcode_ = skstat_ = 0xFF;
    for (int& k : lastKey_) k = -1;
    for (bool& b : lastBottom_) b = false;
    line_ = cycle_ = 0;
    frameDone_ = false;
    samplePhase_ = 0;
    pokeySum_ = 0;
    pokeyCount_ = 0;
    pokeyWrites_.clear();
    cpu_.state() = M6502::State{};
    cpu_.reset();
    forgetLoadedThumbnail();
}

void Atari5200::powerCycle() {
    std::memset(ram_, 0, sizeof ram_);
    reset();
}

// ---- The bus.

uint8_t Atari5200::peek(uint16_t a) const {
    if (a < 0x4000) return ram_[a];
    if (a < 0xC000) return rom_.empty() ? 0xFF : map_[a - 0x4000];
    if (a >= 0xF800) return bios_.empty() ? kBios5200[a - 0xF800] : bios_[a - 0xF800];
    return 0xFF;
}

uint8_t Atari5200::read(uint16_t a) {
    access();
    if (a >= 0xC000 && a < 0xD000) return gtiaRead(a & 0x1F);
    if ((a & 0xFF00) == 0xD400) return anticRead(a & 0x0F);
    if (a >= 0xE800 && a < 0xF000) return pokeyRead(a & 0x0F);
    return peek(a);
}

void Atari5200::write(uint16_t a, uint8_t v) {
    access();
    if (a < 0x4000) ram_[a] = v;
    else if (a >= 0xC000 && a < 0xD000) gtiaWrite(a & 0x1F, v);
    else if ((a & 0xFF00) == 0xD400) anticWrite(a & 0x0F, v);
    else if (a >= 0xE800 && a < 0xF000) pokeyWrite(a & 0x0F, v);
}

void Atari5200::access() {
    // WSYNC holds the processor (its RDY line) to the line's end; ANTIC's reads take their cycles.
    if (wsync_) {
        do cycle();
        while (cycle_ != kWsyncEnd);
        wsync_ = false;
    }
    while (stolen_[static_cast<size_t>(cycle_)]) cycle();
    cycle();
}

void Atari5200::cycle() {
    pokey_.tick();
    if (const uint8_t u = pokey_.takeUnderflows()) {
        // Timers 1, 2 and 4: channels 1, 2 and 4.
        const uint8_t bits = static_cast<uint8_t>((u & 1) | (u & 2) | ((u & 8) ? 4 : 0));
        irqst_ &= static_cast<uint8_t>(~(bits & irqen_));
        updateIrq();
    }
    pokeySum_ += pokey_.output();
    ++pokeyCount_;
    samplePhase_ += sampleRate_ / kClockHz;
    if (samplePhase_ >= 1.0) {
        samplePhase_ -= 1.0;
        const double v = pokeyCount_ ? static_cast<double>(pokeySum_) / pokeyCount_ : 0;
        pokeySum_ = 0;
        pokeyCount_ = 0;
        dc_ += (v - dc_) * 0.0005;
        const int16_t out = static_cast<int16_t>(std::clamp((v - dc_) * 700.0, -32768.0, 32767.0));
        samples_.push_back(out);
        samples_.push_back(out);
    }
    if (++cycle_ == kLineCycles) {
        cycle_ = 0;
        startLine();
    }
    if (cycle_ == kNmiCycle) {
        if (dliPending_) {
            nmist_ |= 0x80;
            if (nmien_ & 0x80) cpu_.setNmi(true), cpu_.setNmi(false);
        }
        if (line_ == kVblankLine) {
            nmist_ |= 0x40;
            if (nmien_ & 0x40) cpu_.setNmi(true), cpu_.setNmi(false);
        }
    } else if (cycle_ == kDrawCycle && line_ >= kFirstLine && line_ < kFirstLine + kHeight) {
        drawLine();
    }
}

void Atari5200::updateIrq() { cpu_.setIrq((~irqst_ & 0xF7) != 0); }

// ---- ANTIC.

void Atari5200::startLine() {
    // The line before: the mode line's next row, or its end.
    if (line_ >= kFirstLine && line_ < kVblankLine && !newModeLine_) {
        if (row_ == lastRow_) newModeLine_ = true;
        else row_ = (row_ + 1) & 15;
    }
    if (++line_ == kLines) line_ = 0;
    dliPending_ = false;
    if (line_ == kVblankLine) frameDone_ = true;
    if (line_ == kFirstLine) {
        waitVbl_ = false;
        newModeLine_ = true;
    }
    keypadScan();
    antic();
}

void Atari5200::planDma(int playfieldBytes, int charBytes, bool lms, bool players, bool missiles) {
    stolen_.fill(false);
    if (missiles) stolen_[0] = true;
    if (players) stolen_[2] = stolen_[3] = stolen_[4] = stolen_[5] = true;
    if (lms) stolen_[6] = stolen_[7] = true;
    // The refresh's nine cycles.
    for (int k = 0; k < 9; ++k) stolen_[static_cast<size_t>(25 + 4 * k)] = true;
    // The playfield's reads, spread over the line as ANTIC's are.
    const int total = playfieldBytes + charBytes;
    for (int i = 0; i < total; ++i) {
        int c = 12 + i * 92 / std::max(total, 1);
        while (c < kWsyncEnd && stolen_[static_cast<size_t>(c)]) ++c;
        if (c < kWsyncEnd) stolen_[static_cast<size_t>(c)] = true;
    }
}

void Atari5200::antic() {
    const bool pmLines = line_ >= kFirstLine && line_ < kVblankLine;
    const bool players = pmLines && (dmactl_ & 0x08);
    const bool missiles = pmLines && (dmactl_ & 0x0C);
    if (pmLines) fetchPlayers();
    if (line_ < kFirstLine || line_ >= kVblankLine || !(dmactl_ & 0x20) || waitVbl_) {
        ir_ = 0;
        planDma(0, 0, false, players, missiles);
        row_ = lastRow_ = 0;
        newModeLine_ = true;
        return;
    }
    auto dlByte = [&] {
        const uint8_t b = peek(dlist_);
        dlist_ = static_cast<uint16_t>((dlist_ & 0xFC00) | ((dlist_ + 1) & 0x03FF));
        return b;
    };
    bool lms = false;
    int screenBytes = 0;
    if (newModeLine_) {
        newModeLine_ = false;
        ir_ = dlByte();
        const int mode = ir_ & 0x0F;
        if (mode == 0) {
            row_ = 0;
            lastRow_ = (ir_ >> 4) & 7;
        } else if (mode == 1) {
            const uint8_t lo = dlByte(), hi = dlByte();
            dlist_ = static_cast<uint16_t>(hi << 8 | lo);
            lms = true;
            if (ir_ & 0x40) waitVbl_ = true;
            row_ = lastRow_ = 0;
        } else {
            if (ir_ & 0x40) {
                const uint8_t lo = dlByte(), hi = dlByte();
                memScan_ = static_cast<uint16_t>(hi << 8 | lo);
                lms = true;
            }
            const int height = kModeLines[mode];
            const bool vs = ir_ & 0x20;
            row_ = (vs && !vscrollOn_) ? (vscrol_ & 15) : 0;
            lastRow_ = (!vs && vscrollOn_) ? (vscrol_ & 15) : height - 1;
            vscrollOn_ = vs;
            // The mode line's bytes: its width (one wider with horizontal scrolling), within
            // the 4K the memory scan counter wraps in.
            int width = dmactl_ & 3;
            if ((ir_ & 0x10) && width && width < 3) ++width;
            lineBytes_ = width ? kWidthClocks[width] / kClocksPerByte[mode] : 0;
            for (int i = 0; i < lineBytes_; ++i)
                lineData_[static_cast<size_t>(i)] = peek(static_cast<uint16_t>((memScan_ & 0xF000) | ((memScan_ + i) & 0x0FFF)));
            memScan_ = static_cast<uint16_t>((memScan_ & 0xF000) | ((memScan_ + lineBytes_) & 0x0FFF));
            screenBytes = lineBytes_;
        }
    }
    const int mode = ir_ & 0x0F;
    const int charBytes = charMode(mode) ? lineBytes_ : 0;
    planDma(screenBytes, charBytes, lms, players, missiles);
    // A display list interrupt on the mode line's last row.
    dliPending_ = (ir_ & 0x80) && row_ == lastRow_;
}

void Atari5200::fetchPlayers() {
    const bool single = dmactl_ & 0x10;
    const uint16_t base = single ? static_cast<uint16_t>((pmbase_ & 0xF8) << 8) : static_cast<uint16_t>((pmbase_ & 0xFC) << 8);
    const int l = single ? line_ : line_ >> 1;
    // VDELAY: in two-line resolution an object with its bit set takes its byte on odd lines only.
    const bool odd = line_ & 1;
    if ((dmactl_ & 0x0C) && (gractl_ & 0x01)) {
        const uint8_t m = peek(static_cast<uint16_t>(base + (single ? 0x300 : 0x180) + l));
        uint8_t keep = 0;
        if (!single && !odd)
            for (int i = 0; i < 4; ++i)
                if (vdelay_ & (1 << i)) keep |= static_cast<uint8_t>(3 << (2 * i));
        grafm_ = static_cast<uint8_t>((grafm_ & keep) | (m & ~keep));
    }
    if ((dmactl_ & 0x08) && (gractl_ & 0x02))
        for (int p = 0; p < 4; ++p) {
            if (!single && !odd && (vdelay_ & (0x10 << p))) continue;
            grafp_[p] = peek(static_cast<uint16_t>(base + (single ? 0x400 + 0x100 * p : 0x200 + 0x80 * p) + l));
        }
}

uint8_t Atari5200::anticRead(uint8_t r) {
    switch (r) {
        case 0x0B: return static_cast<uint8_t>(line_ >> 1);  // VCOUNT
        case 0x0F: return nmist_;
        default: return 0xFF;
    }
}

void Atari5200::anticWrite(uint8_t r, uint8_t v) {
    switch (r) {
        case 0x00: dmactl_ = v; break;
        case 0x01: chactl_ = v; break;
        case 0x02: dlist_ = static_cast<uint16_t>((dlist_ & 0xFF00) | v); break;
        case 0x03: dlist_ = static_cast<uint16_t>((dlist_ & 0x00FF) | v << 8); break;
        case 0x04: hscrol_ = v & 0x0F; break;
        case 0x05: vscrol_ = v & 0x0F; break;
        case 0x07: pmbase_ = v; break;
        case 0x09: chbase_ = v; break;
        case 0x0A: wsync_ = true; break;
        case 0x0E: nmien_ = v; break;
        case 0x0F: nmist_ = 0x1F; break;  // NMIRES
        default: break;
    }
}

// ---- The GTIA.

uint8_t Atari5200::gtiaRead(uint8_t r) {
    if (r < 0x04) return mpf_[r];
    if (r < 0x08) return ppf_[r - 4];
    if (r < 0x0C) return mpl_[r - 8];
    if (r < 0x10) return ppl_[r - 12];
    if (r < 0x14) {
        const int p = r - 0x10;
        const bool down = pads_[p].a;
        if (down && (gractl_ & 0x04)) trigLatch_ &= static_cast<uint8_t>(~(1 << p));
        return (gractl_ & 0x04) ? ((trigLatch_ >> p) & 1) : (down ? 0 : 1);
    }
    if (r == 0x14) return 0x0F;  // PAL: an NTSC console
    return 0x0F;
}

void Atari5200::gtiaWrite(uint8_t r, uint8_t v) {
    if (r < 0x04) hposp_[r] = v;
    else if (r < 0x08) hposm_[r - 4] = v;
    else if (r < 0x0C) sizep_[r - 8] = v & 3;
    else if (r == 0x0C) sizem_ = v;
    else if (r < 0x11) grafp_[r - 0x0D] = v;
    else if (r == 0x11) grafm_ = v;
    else if (r < 0x16) colpm_[r - 0x12] = v;
    else if (r < 0x1A) colpf_[r - 0x16] = v;
    else if (r == 0x1A) colbk_ = v;
    else if (r == 0x1B) prior_ = v;
    else if (r == 0x1C) vdelay_ = v;
    else if (r == 0x1D) {
        gractl_ = v;
        if (!(v & 0x04)) trigLatch_ = 0x0F;
    } else if (r == 0x1E) {  // HITCLR
        std::memset(mpf_, 0, sizeof mpf_);
        std::memset(ppf_, 0, sizeof ppf_);
        std::memset(mpl_, 0, sizeof mpl_);
        std::memset(ppl_, 0, sizeof ppl_);
    } else if (r == 0x1F) consol_ = v;
}

// The line ANTIC and the GTIA show now: the playfield (each colour clock's colour register,
// 0 the background and 1-4 PF0-PF3; a hi-res mode's pixels in halves of one), then the
// players and missiles over it.
void Atari5200::drawLine() {
    constexpr int kClocks = 228;
    uint8_t pf[kClocks] = {};
    uint8_t hires[2 * kClocks] = {};
    uint8_t nibble[kClocks] = {};
    const int mode = ir_ & 0x0F;
    const bool hiresLine = hiresMode(mode);
    const int gtiaMode = prior_ >> 6;
    if (mode >= 2 && lineBytes_ > 0) {
        int width = dmactl_ & 3;
        const bool hs = (ir_ & 0x10) && width;
        const int windowStart = kWidthStart[width], windowEnd = windowStart + kWidthClocks[width];
        if (hs && width < 3) ++width;
        const int start = kWidthStart[width] + (hs ? hscrol_ : 0);
        const int cpb = kClocksPerByte[mode];
        const int r = row_;
        auto setPf = [&](int cc, uint8_t c) {
            if (cc >= windowStart && cc < windowEnd) pf[cc] = c;
        };
        auto setHires = [&](int half, bool on) {
            const int cc = half >> 1;
            if (cc < windowStart || cc >= windowEnd) return;
            pf[cc] = 3;  // PF2 behind
            hires[half] = on;
        };
        for (int i = 0; i < lineBytes_; ++i) {
            const uint8_t d = lineData_[static_cast<size_t>(i)];
            const int x = start + i * cpb;
            if (mode == 2 || mode == 3) {
                int cr = r;
                bool blank = false;
                if (mode == 3) {
                    if ((d & 0x7F) >= 0x60) blank = cr < 2, cr = cr >= 8 ? cr - 8 : cr;
                    else blank = cr >= 8;
                } else cr &= 7;
                if (chactl_ & 0x04) cr = 7 - (cr & 7);
                uint8_t g = blank ? 0 : peek(static_cast<uint16_t>(((chbase_ & 0xFC) << 8) + (d & 0x7F) * 8 + (cr & 7)));
                if (d & 0x80) {
                    if (chactl_ & 0x01) g = 0;
                    if (chactl_ & 0x02) g ^= 0xFF;
                }
                for (int b = 0; b < 8; ++b) setHires(2 * x + b, (g >> (7 - b)) & 1);
            } else if (mode == 4 || mode == 5) {
                int cr = mode == 5 ? (r >> 1) & 7 : r & 7;
                if (chactl_ & 0x04) cr = 7 - cr;
                const uint8_t g = peek(static_cast<uint16_t>(((chbase_ & 0xFC) << 8) + (d & 0x7F) * 8 + cr));
                for (int b = 0; b < 4; ++b) {
                    const int c = (g >> (6 - 2 * b)) & 3;
                    setPf(x + b, static_cast<uint8_t>(c == 3 && (d & 0x80) ? 4 : c));
                }
            } else if (mode == 6 || mode == 7) {
                int cr = mode == 7 ? (r >> 1) & 7 : r & 7;
                if (chactl_ & 0x04) cr = 7 - cr;
                const uint8_t g = peek(static_cast<uint16_t>(((chbase_ & 0xFE) << 8) + (d & 0x3F) * 8 + cr));
                for (int b = 0; b < 8; ++b) setPf(x + b, static_cast<uint8_t>((g >> (7 - b)) & 1 ? 1 + (d >> 6) : 0));
            } else if (mode == 15) {
                for (int b = 0; b < 8; ++b) setHires(2 * x + b, (d >> (7 - b)) & 1);
            } else if (mode == 8 || mode == 10 || mode == 13 || mode == 14) {
                const int w = cpb / 4;  // colour clocks a pixel
                for (int b = 0; b < 4; ++b) {
                    const uint8_t c = static_cast<uint8_t>((d >> (6 - 2 * b)) & 3);
                    for (int k = 0; k < w; ++k) setPf(x + b * w + k, c);
                }
            } else {  // 9, 11, 12: one bit a pixel
                const int w = cpb / 8;
                for (int b = 0; b < 8; ++b) {
                    const uint8_t c = static_cast<uint8_t>((d >> (7 - b)) & 1);
                    for (int k = 0; k < w; ++k) setPf(x + b * w + k, c);
                }
            }
        }
        // The GTIA's own modes read a hi-res line as four bits a colour clock pair.
        if (gtiaMode && hiresLine)
            for (int cc = 0; cc < kClocks; cc += 2)
                nibble[cc] = nibble[cc + 1] = static_cast<uint8_t>(hires[2 * cc] << 3 | hires[2 * cc + 1] << 2 | hires[2 * cc + 2] << 1 |
                                                                  hires[2 * cc + 3]);
    }
    putRow(line_ - kFirstLine, pf, hires, hiresLine && gtiaMode == 0);
    if (gtiaMode && hiresLine) {
        // Repaint the playfield in the GTIA mode's colours.
        plum::VideoFrame& f = *frame_;
        const int y = line_ - kFirstLine;
        for (int x = 0; x < kWidth; ++x) {
            const int cc = kFirstClock + x / 2;
            if (!pf[cc]) continue;
            const size_t i = static_cast<size_t>(y) * plum::VideoFrame::kMaxWidth + static_cast<size_t>(x);
            if (f.info[i].layer == plum::Layer::Sprite) continue;
            const uint8_t n = nibble[cc];
            uint8_t c;
            if (gtiaMode == 1) c = static_cast<uint8_t>((colbk_ & 0xF0) | n);
            else if (gtiaMode == 3) c = static_cast<uint8_t>((n << 4) | (colbk_ & 0x0F));
            else {
                const uint8_t regs[9] = {colpm_[0], colpm_[1], colpm_[2], colpm_[3], colpf_[0], colpf_[1], colpf_[2], colpf_[3], colbk_};
                c = n < 9 ? regs[n] : colbk_;
                c &= 0xFE;
            }
            if (gtiaMode == 3) c &= 0xFE;
            f.rgba[i] = 0xFF000000u | mariaColor(c, false);
        }
    }
}

void Atari5200::putRow(int y, const uint8_t* pf, const uint8_t* hires, bool hiresLine) {
    using plum::Layer;
    using plum::Pixel;
    using plum::Shade;
    plum::VideoFrame& f = *frame_;
    // Each colour clock's players (bits 0-3) and missiles (bits 4-7).
    uint8_t objects[228] = {};
    for (int p = 0; p < 4; ++p) {
        const uint8_t g = grafp_[p];
        if (!g) continue;
        const int w = sizep_[p] == 1 ? 2 : sizep_[p] == 3 ? 4 : 1;
        for (int b = 0; b < 8; ++b)
            if ((g >> (7 - b)) & 1)
                for (int k = 0; k < w; ++k) {
                    const int cc = hposp_[p] + b * w + k;
                    if (cc < 228) objects[cc] |= static_cast<uint8_t>(1 << p);
                }
    }
    for (int m = 0; m < 4; ++m) {
        const int bits = (grafm_ >> (2 * m)) & 3;
        if (!bits) continue;
        const int s = (sizem_ >> (2 * m)) & 3;
        const int w = s == 1 ? 2 : s == 3 ? 4 : 1;
        for (int b = 0; b < 2; ++b)
            if ((bits >> (1 - b)) & 1)
                for (int k = 0; k < w; ++k) {
                    const int cc = hposm_[m] + b * w + k;
                    if (cc < 228) objects[cc] |= static_cast<uint8_t>(0x10 << m);
                }
    }
    // Collisions, over the whole line.
    for (int cc = 0; cc < 228; ++cc) {
        const uint8_t o = objects[cc];
        if (!o) continue;
        const uint8_t pfBit = pf[cc] ? static_cast<uint8_t>(1 << (pf[cc] - 1)) : 0;
        const uint8_t pl = o & 0x0F;
        for (int i = 0; i < 4; ++i) {
            if (o & (1 << i)) {
                ppf_[i] |= pfBit;
                ppl_[i] |= static_cast<uint8_t>(pl & ~(1 << i));
            }
            if (o & (0x10 << i)) {
                mpf_[i] |= pfBit;
                mpl_[i] |= pl;
            }
        }
    }
    if (!drawing_) return;
    const uint8_t pri = prior_ & 0x0F;
    const bool fifth = prior_ & 0x10, multi = prior_ & 0x20;
    auto pfColor = [&](int c) -> uint8_t { return c ? colpf_[c - 1] : colbk_; };
    for (int x = 0; x < kWidth; ++x) {
        const int cc = kFirstClock + x / 2;
        int c = pf[cc];
        uint8_t o = objects[cc];
        // The fifth player: the missiles in PF3's colour, as playfield.
        if (fifth && (o & 0xF0)) {
            c = 4;
            o &= 0x0F;
        }
        uint8_t colour;
        uint16_t reg;
        bool hiresOn = false;
        if (hiresLine && c == 3) hiresOn = hires[2 * cc + (x & 1)];
        int player = -1;
        for (int p = 0; p < 4; ++p)
            if (o & ((1 << p) | (0x10 << p))) {
                player = p;
                break;
            }
        bool showPlayer = player >= 0;
        if (showPlayer && c) {
            if (pri & 0x04) showPlayer = false;
            else if (pri & 0x08) showPlayer = c > 2;
            else if (pri & 0x02) showPlayer = player < 2;
        }
        Layer layer;
        if (showPlayer) {
            colour = colpm_[player];
            if (multi && (player == 0 || player == 2) && (o & (2 << player))) colour |= colpm_[player + 1];
            reg = static_cast<uint16_t>(player);
            layer = Layer::Sprite;
        } else {
            colour = pfColor(c);
            if (hiresOn) colour = static_cast<uint8_t>((colpf_[2] & 0xF0) | (colpf_[1] & 0x0F));
            reg = static_cast<uint16_t>(4 + (c ? c - 1 : 4));
            layer = c ? Layer::Back : Layer::Backdrop;
        }
        const uint32_t rgb = 0xFF000000u | mariaColor(colour & 0xFE, false);
        const size_t i = static_cast<size_t>(y) * plum::VideoFrame::kMaxWidth + static_cast<size_t>(x);
        const Pixel info{colour, layer, false, Shade::Normal, reg};
        f.rgba[i] = rgb;
        f.info[i] = info;
        f.planeB[i] = layer == Layer::Back ? rgb : 0;
        f.planeBInfo[i] = layer == Layer::Back ? info : Pixel{};
        f.planeA[i] = 0;
        f.planeAInfo[i] = Pixel{};
        f.sprites[i] = layer == Layer::Sprite ? rgb : 0;
        f.spriteInfo[i] = layer == Layer::Sprite ? info : Pixel{};
    }
    f.backdrop[static_cast<size_t>(y)] = 0xFF000000u | mariaColor(colbk_ & 0xFE, false);
    f.lines[static_cast<size_t>(y)] = plum::VideoFrame::Line{0, 0, true};
}

// ---- The POKEY's other half.

uint8_t Atari5200::pokeyRead(uint8_t r) {
    if (r < 8) {
        // POT0-7: each controller's stick, across and then down.
        const plum::PadState& p = pads_[r >> 1];
        const bool low = (r & 1) ? p.up : p.left, high = (r & 1) ? p.down : p.right;
        return low ? kPotLow : high ? kPotHigh : kPotCentre;
    }
    switch (r) {
        case 0x08: return 0x00;  // ALLPOT: every pot read
        case 0x09: return kbcode_;
        case 0x0D: return 0xFF;  // SERIN
        case 0x0E: return irqst_;
        case 0x0F: return skstat_;
        default: return pokey_.read(r);
    }
}

void Atari5200::pokeyWrite(uint8_t r, uint8_t v) {
    if (r <= 0x09 || r == 0x0F) {
        pokey_.write(r, v);
        if (logPokey_ && r <= 0x08)
            pokeyWrites_.push_back(static_cast<uint32_t>((line_ * kLineCycles + cycle_) << 16 | r << 8 | v));
    }
    switch (r) {
        case 0x0A: skstat_ |= 0xE0; break;  // SKRES
        case 0x0E:
            irqen_ = v;
            irqst_ |= static_cast<uint8_t>(~v);
            updateIrq();
            break;
        case 0x0F: skctl_ = v; break;
        default: break;
    }
}

// The keypad of the controller CONSOL picks, and its bottom buttons: a new key is KBCODE and
// the keyboard interrupt, a bottom button the break one; SKSTAT shows them held.
void Atari5200::keypadScan() {
    const int sel = consol_ & 3;
    const plum::PadState& p = pads_[sel];
    int key = -1;
    if (p.start) key = kKeyStart;
    else if (p.select) key = kKeyPause;
    else if (p.y) key = kKey1;
    else if (p.x) key = kKey2;
    else if (p.l) key = kKeyStar;
    else if (p.r) key = kKeyHash;
    if (!(skctl_ & 0x02)) key = -1;
    if (key >= 0 && key != lastKey_[sel]) {
        kbcode_ = static_cast<uint8_t>(0x20 | kKeyIndex[key] << 1 | 1);
        if (irqen_ & 0x40) irqst_ &= static_cast<uint8_t>(~0x40);
    }
    lastKey_[sel] = key;
    skstat_ = static_cast<uint8_t>(key >= 0 ? skstat_ & ~0x04 : skstat_ | 0x04);
    const bool bottom = p.b && (skctl_ & 0x02);
    if (bottom && !lastBottom_[sel] && (irqen_ & 0x80)) irqst_ &= static_cast<uint8_t>(~0x80);
    lastBottom_[sel] = bottom;
    skstat_ = static_cast<uint8_t>(bottom ? skstat_ & ~0x08 : skstat_ | 0x08);
    updateIrq();
}

void Atari5200::setPads(const plum::PadState& one, const plum::PadState& two) {
    pads_[0] = one;
    pads_[1] = two;
}

// ---- Frames and sound.

void Atari5200::runFrame() {
    if (!loaded()) return;
    frameDone_ = false;
    int guard = 0;
    while (!frameDone_ && ++guard < 200000) {
        if (cpu_.state().jammed) access();
        else cpu_.step();
    }
    plum::VideoFrame& f = *frame_;
    f.width = kWidth;
    f.height = kHeight;
    f.aspectLines = kHeight;
    f.screenAspect = 0;
    f.oneBackground = false;
    f.interlaced = false;
    f.wideLeft = f.wideRight = 0;
    f.frameNumber = frames_;
    for (const plum::CheatPatch& c : cheats_)
        if (c.address < kRamSize && (c.compare < 0 || ram_[c.address] == c.compare)) ram_[c.address] = static_cast<uint8_t>(c.value);
    ++frames_;
}

uint32_t Atari5200::checksum() { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_, kRamSize)); }

uint32_t Atari5200::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    uint32_t n = 0;
    for (; n < count && address + n < kRamSize; ++n) buffer[n] = ram_[address + n];
    return n;
}

std::string Atari5200::stateError(StateError e) const {
    switch (e) {
        case StateError::NotAState: return plum::tr("el archivo no es un estado de Atari 5200");
        case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
        case StateError::OtherGame: return plum::tr("el estado es de otro cartucho");
        default: return plum::tr("el estado está dañado");
    }
}

void Atari5200::saveBlocks(StateBlocks& blocks) {
    blocks.add("A5CP", [&](plum::StateWriter& w) { cpu_.serialize(w); });
    blocks.add("A5PO", [&](plum::StateWriter& w) {
        pokey_.serialize(w);
        w(irqen_, irqst_, kbcode_, skctl_, skstat_, lastKey_, lastBottom_);
    });
    blocks.add("A5AN", [&](plum::StateWriter& w) {
        w(dmactl_, chactl_, hscrol_, vscrol_, pmbase_, chbase_, nmien_, nmist_, dlist_, memScan_, ir_, row_, lastRow_, newModeLine_,
          vscrollOn_, waitVbl_, dliPending_, lineData_, lineBytes_, wsync_, stolen_);
    });
    blocks.add("A5GT", [&](plum::StateWriter& w) {
        w(hposp_, hposm_, sizep_, sizem_, grafp_, grafm_, colpm_, colpf_, colbk_, prior_, vdelay_, gractl_, consol_, mpf_, ppf_, mpl_,
          ppl_, trigLatch_);
    });
    blocks.add("A5MM", [&](plum::StateWriter& w) { w(ram_, line_, cycle_, twoChips_); });
}

bool Atari5200::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("A5CP")) cpu_.serialize(r);
    else if (id == fourcc("A5PO")) {
        pokey_.serialize(r);
        r(irqen_, irqst_, kbcode_, skctl_, skstat_, lastKey_, lastBottom_);
    } else if (id == fourcc("A5AN"))
        r(dmactl_, chactl_, hscrol_, vscrol_, pmbase_, chbase_, nmien_, nmist_, dlist_, memScan_, ir_, row_, lastRow_, newModeLine_,
          vscrollOn_, waitVbl_, dliPending_, lineData_, lineBytes_, wsync_, stolen_);
    else if (id == fourcc("A5GT"))
        r(hposp_, hposm_, sizep_, sizem_, grafp_, grafm_, colpm_, colpf_, colbk_, prior_, vdelay_, gractl_, consol_, mpf_, ppf_, mpl_,
          ppl_, trigLatch_);
    else if (id == fourcc("A5MM")) {
        r(ram_, line_, cycle_, twoChips_);
        buildMap();
    }
    return r.ok();
}

bool decodeCheat5200(const std::string& code, plum::CheatPatch* out, std::string* error) {
    const size_t colon = code.find(':');
    auto hex = [](const std::string& s, uint32_t* v) {
        if (s.empty() || s.size() > 4) return false;
        uint32_t n = 0;
        for (char c : s) {
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return false;
            n = n << 4 | static_cast<uint32_t>(d);
        }
        *v = n;
        return true;
    };
    uint32_t a = 0, value = 0;
    if (colon == std::string::npos || !hex(code.substr(0, colon), &a) || !hex(code.substr(colon + 1), &value) || value > 0xFF) {
        if (error) *error = plum::tr("un código de Atari 5200 es una dirección de la RAM y su byte: XXXX:YY");
        return false;
    }
    if (a >= Atari5200::kRamSize) {
        if (error) *error = plum::tr("la dirección no es de la RAM (0000-3FFF)");
        return false;
    }
    out->address = a;
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plumatari
