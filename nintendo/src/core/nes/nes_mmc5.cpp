// 5: Nintendo MMC5 (ExROM boards: Castlevania III, Just Breed, Uchuu Keibitai SDF, the
// Koei games...). Its PRG banks can be ROM or RAM; it keeps two sets of CHR banks (one
// for 8x16 sprites, one for the background); it has 1 KB of its own RAM (ExRAM), which
// can be a nametable, a tile and palette for each background tile, or plain RAM; a fill
// nametable; a vertical split of the screen; a scanline counter it finds by watching the
// PPU's reads; a multiplier; and two pulse channels and a PCM channel of sound.
//
// It takes the PPU's whole bus: what it gives back for each fetch depends on which fetch
// of the line it is, which it counts as the real chip does, from the addresses alone.
// The behaviour follows the nesdev wiki and Mesen's MMC5.

#include <algorithm>

#include "nes_mappers.h"

namespace plumnin::nes {
namespace {

constexpr uint8_t kLength[32] = {10, 254, 20, 2,  40, 4,  80, 6,  160, 8,  60, 10, 14, 12, 26, 14,
                                 12, 16,  24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30};
constexpr uint8_t kDuty[4][8] = {
    {0, 1, 0, 0, 0, 0, 0, 0}, {0, 1, 1, 0, 0, 0, 0, 0}, {0, 1, 1, 1, 1, 0, 0, 0}, {1, 0, 0, 1, 1, 1, 1, 1}};

// One of the MMC5's pulse channels: an APU pulse without the sweep, its envelope and
// length counter clocked at a fixed 240 Hz.
struct Pulse {
    uint8_t duty = 0, step = 0, volume = 0, length = 0, divider = 0, decay = 0;
    bool halt = false, constant = false, start = false, enabled = false;
    uint16_t period = 0, timer = 0;

    template <class Ar>
    void io(Ar& ar) {
        ar(duty, step, volume, length, divider, decay, halt, constant, start, enabled, period, timer);
    }
    void write(int reg, uint8_t v) {
        switch (reg) {
            case 0:
                duty = v >> 6;
                halt = v & 0x20;
                constant = v & 0x10;
                volume = v & 0x0F;
                break;
            case 2: period = static_cast<uint16_t>((period & 0x700) | v); break;
            case 3:
                period = static_cast<uint16_t>((period & 0xFF) | (v & 7) << 8);
                if (enabled) length = kLength[v >> 3];
                step = 0;
                start = true;
                break;
            default: break;  // no sweep
        }
    }
    void clockTimer() {
        if (timer == 0) {
            timer = period;
            step = (step + 1) & 7;
        } else {
            --timer;
        }
    }
    void clockFrame() {
        if (start) {
            start = false;
            decay = 15;
            divider = volume;
        } else if (divider == 0) {
            divider = volume;
            if (decay) --decay;
            else if (halt) decay = 15;
        } else {
            --divider;
        }
        if (length && !halt) --length;
    }
    int output() const { return length && kDuty[duty][step] ? (constant ? volume : decay) : 0; }
};

class Mmc5 : public Mapper {
public:
    bool ownsPpuBus() const override { return true; }
    bool hasAudio() const override { return true; }

    void reset() override {
        Mapper::reset();
        prgMode_ = 3;
        chrMode_ = 0;
        ramProtect1_ = ramProtect2_ = 0;
        exMode_ = 0;
        ntMapping_ = 0;
        fillTile_ = fillAttr_ = 0;
        prgRegs_ = {0, 0, 0, 0, 0xFF};
        chrRegs_.fill(0);
        chrUpper_ = 0;
        lastSetB_ = false;
        ppuCtrl_ = ppuMask_ = 0;
        splitControl_ = splitScroll_ = splitBank_ = 0;
        inSplit_ = false;
        splitTile_ = 0;
        irqTarget_ = 0;
        irqEnabled_ = irqPending_ = inFrame_ = needInFrame_ = false;
        scanline_ = 0;
        idle_ = 0;
        lastAddress_ = 0;
        sameReads_ = 0;
        fetch_ = 0;
        exAddress_ = 0;
        exCount_ = 0;
        exBank_ = 0;
        multiplicand_ = multiplier_ = 0;
        exRam_.fill(0);
        pulse_[0] = pulse_[1] = Pulse{};
        pcmReadMode_ = pcmIrqOn_ = false;
        pcm_ = 0;
        frameCycles_ = 0;
        updatePrg();
    }

    uint8_t cpuRead(uint16_t a, uint8_t openBus) override {
        if (a >= 0x8000) {
            if (a == 0xFFFA || a == 0xFFFB) leaveFrame();  // the NMI's vector: the frame is over
            return prgRead(a, openBus);
        }
        if (a >= 0x6000) return prgRead(a, openBus);
        if (a >= 0x5C00) return exMode_ >= 2 ? exRam_[a & 0x3FF] : openBus;
        switch (a) {
            case 0x5010: return 0;  // the PCM's IRQ (read mode) is not emulated
            case 0x5015:
                return static_cast<uint8_t>((openBus & 0xFC) | (pulse_[0].length ? 1 : 0) | (pulse_[1].length ? 2 : 0));
            case 0x5204: {
                const uint8_t v = static_cast<uint8_t>((irqPending_ ? 0x80 : 0) | (inFrame_ ? 0x40 : 0) | (openBus & 0x3F));
                irqPending_ = false;
                return v;
            }
            case 0x5205: return static_cast<uint8_t>(multiplicand_ * multiplier_);
            case 0x5206: return static_cast<uint8_t>((multiplicand_ * multiplier_) >> 8);
            default: return openBus;
        }
    }

    void cpuWrite(uint16_t a, uint8_t v) override {
        if (a >= 0x6000) {
            prgWrite(a, v);
            return;
        }
        if (a >= 0x5C00) {
            // Modes 0 and 1: written only while the PPU renders (0 otherwise); 3: read-only.
            if (exMode_ <= 1) exRam_[a & 0x3FF] = inFrame_ ? v : 0;
            else if (exMode_ == 2) exRam_[a & 0x3FF] = v;
            return;
        }
        if (a >= 0x5113 && a <= 0x5117) {
            prgRegs_[static_cast<size_t>(a - 0x5113)] = v;
            updatePrg();
            return;
        }
        if (a >= 0x5120 && a <= 0x512B) {
            chrRegs_[static_cast<size_t>(a - 0x5120)] = static_cast<uint16_t>(v | chrUpper_ << 8);
            lastSetB_ = a >= 0x5128;
            return;
        }
        switch (a) {
            case 0x5000: case 0x5001: case 0x5002: case 0x5003: pulse_[0].write(a & 3, v); break;
            case 0x5004: case 0x5005: case 0x5006: case 0x5007: pulse_[1].write(a & 3, v); break;
            case 0x5010:
                pcmReadMode_ = v & 1;
                pcmIrqOn_ = v & 0x80;
                break;
            case 0x5011:
                if (!pcmReadMode_ && v) pcm_ = v;
                break;
            case 0x5015:
                for (int i = 0; i < 2; ++i) {
                    pulse_[i].enabled = (v >> i) & 1;
                    if (!pulse_[i].enabled) pulse_[i].length = 0;
                }
                break;
            case 0x5100: prgMode_ = v & 3, updatePrg(); break;
            case 0x5101: chrMode_ = v & 3; break;
            case 0x5102: ramProtect1_ = v & 3; break;
            case 0x5103: ramProtect2_ = v & 3; break;
            case 0x5104: exMode_ = v & 3; break;
            case 0x5105: ntMapping_ = v; break;
            case 0x5106: fillTile_ = v; break;
            case 0x5107: fillAttr_ = v & 3; break;
            case 0x5130: chrUpper_ = v & 3; break;
            case 0x5200: splitControl_ = v; break;
            case 0x5201: splitScroll_ = v; break;
            case 0x5202: splitBank_ = v; break;
            case 0x5203: irqTarget_ = v; break;
            case 0x5204: irqEnabled_ = v & 0x80; break;
            case 0x5205: multiplicand_ = v; break;
            case 0x5206: multiplier_ = v; break;
            default: break;
        }
    }

    void cpuClock() override {
        // No PPU read for 3 processor cycles: it stopped rendering (vblank, or turned off).
        if (idle_ && --idle_ == 0) leaveFrame();
        if (++apuPhase_ & 1) {
            pulse_[0].clockTimer();
            pulse_[1].clockTimer();
        }
        if (++frameCycles_ >= 7457) {  // about 240 Hz
            frameCycles_ = 0;
            pulse_[0].clockFrame();
            pulse_[1].clockFrame();
        }
    }

    bool irq() const override { return irqPending_ && irqEnabled_; }

    float audio() const override {
        const int p = pulse_[0].output() + pulse_[1].output();
        const float pulses = p ? 95.88f / (8128.0f / static_cast<float>(p) + 100.0f) : 0.0f;
        // Its polarity is the opposite of the APU's.
        return -(pulses + static_cast<float>(pcm_) * 0.0012f);
    }

    void ppuRegisterWrite(uint16_t a, uint8_t v) override {
        if (a == 0x2000) {
            ppuCtrl_ = v;
            if (!(v & 0x20)) lastSetB_ = false;  // 8x8 sprites forget which set was written last
        } else {
            ppuMask_ = v;
        }
    }

    uint8_t ppuRead(uint16_t a, uint8_t* vram) override {
        a &= 0x3FFF;
        const bool ntFetch = a >= 0x2000 && a < 0x3F00 && (a & 0x3FF) < 0x3C0;
        if (ntFetch) {
            ++fetch_;
            if (!inFrame_ && needInFrame_) {
                needInFrame_ = false;
                inFrame_ = true;
            }
        }
        // Three reads of the same nametable address in a row (the two dummy fetches at the
        // end of a line and the first of the next): the read after them starts a line.
        if (sameReads_ >= 2) {
            if (!inFrame_ && !needInFrame_) {
                needInFrame_ = true;
                scanline_ = 0;
            } else if (++scanline_ == irqTarget_) {
                irqPending_ = true;
            }
        } else if (a >= 0x2000 && a < 0x3000 && a == lastAddress_) {
            if (++sameReads_ >= 2) fetch_ = 0;
        }
        if (a != lastAddress_) sameReads_ = 0;
        idle_ = 3;
        lastAddress_ = a;

        // The fetches of a line, as counted from its first nametable fetch: 0-31 the
        // background tiles of columns 2-33, 32-47 the sprites' two dummy fetches each, 48
        // and 49 the first two tiles of the next line, 50 and 51 the dummy fetches.
        const bool spriteFetch = fetch_ >= 32 && fetch_ < 48;
        if (inFrame_ && exMode_ <= 1 && !spriteFetch) {
            if (splitControl_ & 0x80) {
                const uint8_t line = static_cast<uint8_t>(fetch_ >= 48 ? scanline_ + 1 : scanline_);
                const int vs = (line + splitScroll_) % 240;
                const int column = fetch_ < 32 ? fetch_ + 2 : fetch_ - 48;
                if (a >= 0x2000) {
                    if (ntFetch) {
                        if (column == 0) inSplit_ = !(splitControl_ & 0x40);
                        if (column == (splitControl_ & 0x1F) && fetch_ < 50) inSplit_ = !inSplit_;
                        else if (column > 32) inSplit_ = false;
                        if (inSplit_) {
                            splitTile_ = static_cast<uint16_t>((vs & 0xF8) << 2 | (column & 0x1F));
                            return exRam_[splitTile_];
                        }
                    } else if (inSplit_) {
                        const int shift = ((splitTile_ >> 4) & 4) | (splitTile_ & 2);
                        const int at = 0x3C0 | ((splitTile_ & 0x380) >> 4) | ((splitTile_ & 0x1F) >> 2);
                        return static_cast<uint8_t>(((exRam_[static_cast<size_t>(at)] >> shift) & 3) * 0x55);
                    }
                } else if (inSplit_) {
                    return chrAt(static_cast<uint32_t>(splitBank_) << 12 | (((a & ~7) | (vs & 7)) & 0xFFF));
                }
            }
            if (exMode_ == 1) {
                // Extended attributes: the ExRAM byte of each tile gives its palette and,
                // with 5130, a 4 KB CHR bank for its pattern.
                if (ntFetch) {
                    exAddress_ = a & 0x3FF;
                    exCount_ = 3;
                } else if (exCount_ > 0) {
                    if (--exCount_ == 2) {
                        const uint8_t e = exRam_[exAddress_];
                        exBank_ = static_cast<uint16_t>((e & 0x3F) | chrUpper_ << 6);
                        return static_cast<uint8_t>((e >> 6) * 0x55);
                    }
                    return chrAt(static_cast<uint32_t>(exBank_) << 12 | (a & 0xFFF));
                }
            }
        }
        if (a >= 0x2000) return ntRead(a, vram);
        const bool large = ppuCtrl_ & 0x20;
        const bool setA = !large || (inFrame_ ? spriteFetch : !lastSetB_);
        return chrAt(chrOffset(a, setA));
    }

    void ppuWrite(uint16_t a, uint8_t v, uint8_t* vram) override {
        a &= 0x3FFF;
        if (a < 0x2000) {
            if (chrIsRam_) chr_[chrOffset(a, !(ppuCtrl_ & 0x20) || !lastSetB_) % chr_.size()] = v;
            return;
        }
        const int m = (ntMapping_ >> (((a >> 10) & 3) * 2)) & 3;
        if (m <= 1) vram[static_cast<size_t>(m) * 0x400 + (a & 0x3FF)] = v;
        else if (m == 2 && exMode_ <= 1) exRam_[a & 0x3FF] = v;
    }

    uint8_t ppuPeek(uint16_t a, const uint8_t* vram, bool sprite) const override {
        a &= 0x3FFF;
        if (a >= 0x2000) return ntRead(a, vram);
        return chrAt(chrOffset(a, sprite || !(ppuCtrl_ & 0x20)));
    }

protected:
    template <class Ar>
    void state(Ar& ar) {
        ar(prgMode_, chrMode_, ramProtect1_, ramProtect2_, exMode_, ntMapping_, fillTile_, fillAttr_, prgRegs_,
           chrRegs_, chrUpper_, lastSetB_, ppuCtrl_, ppuMask_, splitControl_, splitScroll_, splitBank_, inSplit_,
           splitTile_, irqTarget_, irqEnabled_, irqPending_, inFrame_, needInFrame_, scanline_, idle_, lastAddress_,
           sameReads_, fetch_, exAddress_, exCount_, exBank_, multiplicand_, multiplier_, exRam_, pcmReadMode_,
           pcmIrqOn_, pcm_, frameCycles_, apuPhase_, prgSlots_, ramSlot_);
        pulse_[0].io(ar);
        pulse_[1].io(ar);
    }
    void saveExtra(StateWriter& w) override { state(w); }
    void loadExtra(StateReader& r) override { state(r); }

private:
    // Where each 8 KB slot of 8000-FFFF points: bit 31 set for PRG RAM (the rest its
    // offset in it), 0xFFFFFFFF for nothing there; otherwise an offset in the PRG ROM.
    static constexpr uint32_t kRam = 0x80000000u, kNone = 0xFFFFFFFFu;

    void leaveFrame() {
        inFrame_ = needInFrame_ = false;
        scanline_ = 0;
        irqPending_ = false;
        lastAddress_ = 0;
        sameReads_ = 0;
    }

    // An 8 KB RAM bank (the low 3 bits of a bank register), on the boards Nintendo made:
    // one 8 KB chip answers banks 0-3, two answer 0-3 and 4-7, 32 KB is banks 0-3.
    uint32_t ramBank(uint8_t bank) const {
        bank &= 7;
        const size_t size = prgRam_.size();
        if (size == 0) return kNone;
        if (size == 0x2000) return bank < 4 ? kRam : kNone;
        if (size == 0x4000) return kRam | static_cast<uint32_t>(bank >> 2) * 0x2000;
        if (size == 0x8000) return bank < 4 ? kRam | static_cast<uint32_t>(bank) * 0x2000 : kNone;
        return kRam | static_cast<uint32_t>((bank * 0x2000u) % size);
    }
    uint32_t romBank(int bank) const {
        const int n = prgBanks8();
        return static_cast<uint32_t>(((bank % n) + n) % n) * 0x2000;
    }
    // Slot `slot` from bank register `reg` (0-4: 5113-5117), `low` the bank's low bits
    // that the slot's place in a 16 or 32 KB window gives.
    void setSlot(int slot, int reg, uint8_t keep, int low) {
        const uint8_t v = prgRegs_[static_cast<size_t>(reg)];
        const bool rom = reg == 4 || (v & 0x80);
        const uint8_t bank = static_cast<uint8_t>((v & keep) | low);
        prgSlots_[static_cast<size_t>(slot)] = rom ? romBank(bank & 0x7F) : ramBank(bank);
        if (rom) prgMap_[static_cast<size_t>(slot)] = prgSlots_[static_cast<size_t>(slot)];
    }
    void updatePrg() {
        ramSlot_ = ramBank(prgRegs_[0]);
        switch (prgMode_) {
            case 0:
                for (int i = 0; i < 4; ++i) setSlot(i, 4, 0x7C, i);
                break;
            case 1:
                setSlot(0, 2, 0xFE, 0), setSlot(1, 2, 0xFE, 1);
                setSlot(2, 4, 0x7E, 0), setSlot(3, 4, 0x7E, 1);
                break;
            case 2:
                setSlot(0, 2, 0xFE, 0), setSlot(1, 2, 0xFE, 1);
                setSlot(2, 3, 0xFF, 0), setSlot(3, 4, 0xFF, 0);
                break;
            default:
                for (int i = 0; i < 4; ++i) setSlot(i, i + 1, 0xFF, 0);
                break;
        }
    }
    uint8_t prgRead(uint16_t a, uint8_t openBus) const {
        const uint32_t s = a < 0x8000 ? ramSlot_ : prgSlots_[static_cast<size_t>((a >> 13) & 3)];
        if (s == kNone) return openBus;
        if (s & kRam) return prgRam_[((s & ~kRam) + (a & 0x1FFF)) % prgRam_.size()];
        return prg_[s + (a & 0x1FFF)];
    }
    void prgWrite(uint16_t a, uint8_t v) {
        const uint32_t s = a < 0x8000 ? ramSlot_ : prgSlots_[static_cast<size_t>((a >> 13) & 3)];
        if (s == kNone || !(s & kRam) || ramProtect1_ != 2 || ramProtect2_ != 1) return;
        uint8_t& b = prgRam_[((s & ~kRam) + (a & 0x1FFF)) % prgRam_.size()];
        if (b != v) ramChanged_ = true;
        b = v;
    }

    uint8_t ntRead(uint16_t a, const uint8_t* vram) const {
        const int m = (ntMapping_ >> (((a >> 10) & 3) * 2)) & 3;
        const size_t off = a & 0x3FF;
        switch (m) {
            case 0: case 1: return vram[static_cast<size_t>(m) * 0x400 + off];
            case 2: return exMode_ <= 1 ? exRam_[off] : 0;
            default: return off < 0x3C0 ? fillTile_ : static_cast<uint8_t>(fillAttr_ * 0x55);
        }
    }

    uint8_t chrAt(uint32_t offset) const { return chr_[offset % chr_.size()]; }
    // A pattern address through the CHR banks: set A (5120-5127: the sprites, and
    // everything with 8x8 sprites) or set B (5128-512B: the background with 8x16 ones).
    uint32_t chrOffset(uint16_t a, bool setA) const {
        const int slot = (a >> 10) & 7;
        uint32_t bank;  // in 1 KB units
        switch (chrMode_) {
            case 0: bank = chrRegs_[setA ? 7u : 11u] * 8u + static_cast<uint32_t>(slot); break;
            case 1:
                bank = chrRegs_[setA ? (slot < 4 ? 3u : 7u) : 11u] * 4u + static_cast<uint32_t>(slot & 3);
                break;
            case 2:
                bank = chrRegs_[setA ? static_cast<size_t>((slot >> 1) * 2 + 1) : ((slot >> 1) & 1 ? 11u : 9u)] * 2u +
                       static_cast<uint32_t>(slot & 1);
                break;
            default: bank = chrRegs_[setA ? static_cast<size_t>(slot) : static_cast<size_t>(8 + (slot & 3))]; break;
        }
        return bank * 0x400 + (a & 0x3FF);
    }

    uint8_t prgMode_ = 3, chrMode_ = 0, ramProtect1_ = 0, ramProtect2_ = 0, exMode_ = 0, ntMapping_ = 0;
    uint8_t fillTile_ = 0, fillAttr_ = 0, chrUpper_ = 0, ppuCtrl_ = 0, ppuMask_ = 0;
    std::array<uint8_t, 5> prgRegs_{};
    std::array<uint16_t, 12> chrRegs_{};
    bool lastSetB_ = false;
    uint8_t splitControl_ = 0, splitScroll_ = 0, splitBank_ = 0;
    bool inSplit_ = false;
    uint16_t splitTile_ = 0;
    uint8_t irqTarget_ = 0, scanline_ = 0, idle_ = 0, sameReads_ = 0, exCount_ = 0;
    bool irqEnabled_ = false, irqPending_ = false, inFrame_ = false, needInFrame_ = false;
    uint16_t lastAddress_ = 0, exAddress_ = 0, exBank_ = 0;
    int32_t fetch_ = 0;
    uint8_t multiplicand_ = 0, multiplier_ = 0;
    std::array<uint8_t, 0x400> exRam_{};
    Pulse pulse_[2];
    bool pcmReadMode_ = false, pcmIrqOn_ = false;
    uint8_t pcm_ = 0;
    uint16_t frameCycles_ = 0;
    uint8_t apuPhase_ = 0;
    std::array<uint32_t, 4> prgSlots_{};
    uint32_t ramSlot_ = 0;
};

}  // namespace

std::unique_ptr<Mapper> makeMmc5() { return std::make_unique<Mmc5>(); }

}  // namespace plumnin::nes
