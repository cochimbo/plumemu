// Konami's VRC chips:
//   75       VRC1 (Ganbare Goemon!, Jajamaru Ninpouchou, King Kong 2...)
//   22       VRC2a (TwinBee 3, Ganbare Pennant Race)
//   23, 25   VRC2b/c and VRC4b/d/e/f (Contra and Gradius II in Japan, Tiny Toon Adventures...)
//   21       VRC4a/c (Wai Wai World 2, Ganbare Goemon Gaiden 2)
//   73       VRC3 (Salamander)
//   24, 26   VRC6 with its sound (Akumajou Densetsu, Madara, Esper Dream 2)
//   85       VRC7 with its FM sound (Lagrange Point, Tiny Toon Adventures 2)
//
// The VRC2 and VRC4 boards wire the chip's two register address lines to different
// processor address lines. With an NES 2.0 submapper the wiring is known; without one,
// both possible lines of each mapper number are taken, which every licensed game
// survives. The behaviour follows the nesdev wiki and Mesen's VRC mappers.

#include <vector>

#include "nes_mappers.h"
#include "ymfm_opl.h"

namespace plumnin::nes {
namespace {

// The VRC4/VRC6/VRC7 IRQ: an 8-bit counter clocked once a scanline (a prescaler of
// 341 / 3 processor cycles) or every cycle, that reloads and asks for the IRQ when it
// overflows.
struct VrcIrq {
    uint8_t latch = 0, counter = 0;
    int16_t prescaler = 0;
    bool enabled = false, enableAfterAck = false, cycleMode = false, pending = false;

    template <class Ar>
    void io(Ar& ar) {
        ar(latch, counter, prescaler, enabled, enableAfterAck, cycleMode, pending);
    }
    void control(uint8_t v) {
        enableAfterAck = v & 1;
        enabled = v & 2;
        cycleMode = v & 4;
        if (enabled) {
            counter = latch;
            prescaler = 341;
        }
        pending = false;
    }
    void acknowledge() {
        enabled = enableAfterAck;
        pending = false;
    }
    void clock() {
        if (!enabled) return;
        prescaler = static_cast<int16_t>(prescaler - 3);
        if (!cycleMode && prescaler > 0) return;
        prescaler = static_cast<int16_t>(prescaler + 341);
        if (counter == 0xFF) {
            counter = latch;
            pending = true;
        } else {
            ++counter;
        }
    }
};

// 75: VRC1. Three 8 KB PRG banks, two 4 KB CHR banks with their high bit in 9000.
class Vrc1 : public Mapper {
public:
    void reset() override {
        Mapper::reset();
        chrLo_ = {0, 0};
        control_ = 0;
        setPrg8(3, -1);
        update();
    }
    void cpuWrite(uint16_t a, uint8_t v) override {
        if (a < 0x8000) {
            Mapper::cpuWrite(a, v);
            return;
        }
        switch (a & 0xF000) {
            case 0x8000: setPrg8(0, v & 0x0F); break;
            case 0x9000: control_ = v; break;
            case 0xA000: setPrg8(1, v & 0x0F); break;
            case 0xC000: setPrg8(2, v & 0x0F); break;
            case 0xE000: chrLo_[0] = v & 0x0F; break;
            case 0xF000: chrLo_[1] = v & 0x0F; break;
            default: break;
        }
        update();
    }

private:
    void update() {
        // Four-screen boards ignore the mirroring bit.
        if (info_.mirroring != Mirroring::FourScreen)
            setMirroring(control_ & 1 ? Mirroring::Horizontal : Mirroring::Vertical);
        setChr4(0, chrLo_[0] | (control_ & 2) << 3);
        setChr4(1, chrLo_[1] | (control_ & 4) << 2);
    }
    std::array<uint8_t, 2> chrLo_{};
    uint8_t control_ = 0;
    NES_MAPPER_STATE(chrLo_, control_)
};

// 21, 22, 23, 25: VRC2 and VRC4.
class Vrc24 : public Mapper {
public:
    Vrc24(int mapper, int submapper) : mapper_(mapper), submapper_(submapper) {
        // VRC2: 22 always, 23 and 25 with submapper 3. Without a submapper, 23 and 25
        // could be either: VRC4 is taken, whose IRQ VRC2 games never touch.
        vrc2_ = mapper == 22 || ((mapper == 23 || mapper == 25) && submapper == 3);
        // Mapper 23 without a submapper is most often a VRC2b: its 9000-9003 all set the
        // mirroring, as on the VRC2 (the VRC4e's PRG mode is left out), but the IRQ works.
        prgModeOn_ = !vrc2_ && !(mapper == 23 && submapper == 0);
    }
    void reset() override {
        Mapper::reset();
        prg0_ = prg1_ = 0;
        prgMode_ = 0;
        chrLo_.fill(0);
        chrHi_.fill(0);
        irq_ = VrcIrq{};
        update();
    }
    void cpuWrite(uint16_t a, uint8_t v) override {
        if (a < 0x8000) {
            Mapper::cpuWrite(a, v);
            return;
        }
        const int reg = registerLine(a);
        switch (a & 0xF000) {
            case 0x8000: prg0_ = v & 0x1F; break;
            case 0x9000:
                if (!prgModeOn_ || reg <= 1) {
                    static const Mirroring m[4] = {Mirroring::Vertical, Mirroring::Horizontal, Mirroring::SingleA,
                                                   Mirroring::SingleB};
                    setMirroring(m[v & (vrc2_ ? 1 : 3)]);
                } else {
                    prgMode_ = (v >> 1) & 1;
                }
                break;
            case 0xA000: prg1_ = v & 0x1F; break;
            case 0xF000:
                if (vrc2_) break;
                switch (reg) {
                    case 0: irq_.latch = static_cast<uint8_t>((irq_.latch & 0xF0) | (v & 0x0F)); break;
                    case 1: irq_.latch = static_cast<uint8_t>((irq_.latch & 0x0F) | (v & 0x0F) << 4); break;
                    case 2: irq_.control(v); break;
                    default: irq_.acknowledge(); break;
                }
                break;
            default: {  // B000-E003: the CHR banks, a nibble at a time
                const size_t i = static_cast<size_t>((((a >> 12) & 7) - 3) * 2 + (reg >> 1));
                if (reg & 1) chrHi_[i] = v & 0x1F;
                else chrLo_[i] = v & 0x0F;
                break;
            }
        }
        update();
    }
    void cpuClock() override {
        if (!vrc2_) irq_.clock();
    }
    bool irq() const override { return irq_.pending; }

protected:
    template <class Ar>
    void state(Ar& ar) {
        ar(prg0_, prg1_, prgMode_, chrLo_, chrHi_);
        irq_.io(ar);
    }
    void saveExtra(StateWriter& w) override { state(w); }
    void loadExtra(StateReader& r) override { state(r); }

private:
    // The chip's A0 and A1 (0-3) from the processor's address, as the board wires them.
    int registerLine(uint16_t a) const {
        auto bit = [a](int n) { return (a >> n) & 1; };
        int a0 = 0, a1 = 0;
        switch (mapper_) {
            case 21:
                if (submapper_ == 2) a0 = bit(6), a1 = bit(7);           // VRC4c
                else if (submapper_ == 1) a0 = bit(1), a1 = bit(2);      // VRC4a
                else a0 = bit(1) | bit(6), a1 = bit(2) | bit(7);
                break;
            case 22: a0 = bit(1), a1 = bit(0); break;  // VRC2a
            case 23:
                if (submapper_ == 2) a0 = bit(2), a1 = bit(3);           // VRC4e
                else if (submapper_ == 1 || submapper_ == 3) a0 = bit(0), a1 = bit(1);  // VRC4f, VRC2b
                else a0 = bit(0) | bit(2), a1 = bit(1) | bit(3);
                break;
            default:  // 25
                if (submapper_ == 2) a0 = bit(3), a1 = bit(2);           // VRC4d
                else if (submapper_ == 1 || submapper_ == 3) a0 = bit(1), a1 = bit(0);  // VRC4b, VRC2c
                else a0 = bit(1) | bit(3), a1 = bit(0) | bit(2);
                break;
        }
        return a0 | a1 << 1;
    }
    void update() {
        for (int i = 0; i < 8; ++i) {
            int bank = chrLo_[static_cast<size_t>(i)] | chrHi_[static_cast<size_t>(i)] << 4;
            if (mapper_ == 22) bank >>= 1;  // VRC2a leaves out the CHR banks' low bit
            setChr1(i, bank);
        }
        if (prgMode_) {
            setPrg8(0, -2), setPrg8(2, prg0_);
        } else {
            setPrg8(0, prg0_), setPrg8(2, -2);
        }
        setPrg8(1, prg1_);
        setPrg8(3, -1);
    }

    int mapper_, submapper_;
    bool vrc2_ = false, prgModeOn_ = true;
    uint8_t prg0_ = 0, prg1_ = 0, prgMode_ = 0;
    std::array<uint8_t, 8> chrLo_{}, chrHi_{};
    VrcIrq irq_;
};

// 73: VRC3. One 16 KB PRG bank, 8 KB of CHR RAM, and a 16-bit cycle counter IRQ.
class Vrc3 : public Mapper {
public:
    void reset() override {
        Mapper::reset();
        latch_ = counter_ = 0;
        control_ = 0;
        irq_ = false;
    }
    void cpuWrite(uint16_t a, uint8_t v) override {
        if (a < 0x8000) {
            Mapper::cpuWrite(a, v);
            return;
        }
        const int shift = ((a >> 12) & 3) * 4;
        switch (a & 0xF000) {
            case 0x8000: case 0x9000: case 0xA000: case 0xB000:
                latch_ = static_cast<uint16_t>((latch_ & ~(0xF << shift)) | (v & 0x0F) << shift);
                break;
            case 0xC000:
                control_ = v & 7;
                if (control_ & 2) counter_ = latch_;
                irq_ = false;
                break;
            case 0xD000:
                irq_ = false;
                control_ = static_cast<uint8_t>((control_ & ~2) | (control_ & 1) << 1);
                break;
            case 0xF000: setPrg16(0, v & 7); break;
            default: break;
        }
    }
    void cpuClock() override {
        if (!(control_ & 2)) return;
        if (control_ & 4) {  // 8-bit mode: only the low byte counts
            uint8_t lo = static_cast<uint8_t>(counter_);
            if (++lo == 0) {
                irq_ = true;
                lo = static_cast<uint8_t>(latch_);
            }
            counter_ = static_cast<uint16_t>((counter_ & 0xFF00) | lo);
        } else if (++counter_ == 0) {
            irq_ = true;
            counter_ = latch_;
        }
    }
    bool irq() const override { return irq_; }

private:
    uint16_t latch_ = 0, counter_ = 0;
    uint8_t control_ = 0;
    bool irq_ = false;
    NES_MAPPER_STATE(latch_, counter_, control_, irq_)
};

// The VRC6's sound: two pulses with 16-step duty and a sawtooth.
struct Vrc6Pulse {
    uint8_t volume = 0, duty = 0, step = 0;
    bool ignoreDuty = false, enabled = false;
    uint16_t period = 0, timer = 1;

    template <class Ar>
    void io(Ar& ar) {
        ar(volume, duty, step, ignoreDuty, enabled, period, timer);
    }
    void write(int reg, uint8_t v) {
        switch (reg) {
            case 0:
                volume = v & 0x0F;
                duty = (v >> 4) & 7;
                ignoreDuty = v & 0x80;
                break;
            case 1: period = static_cast<uint16_t>((period & 0xF00) | v); break;
            case 2:
                period = static_cast<uint16_t>((period & 0xFF) | (v & 0x0F) << 8);
                enabled = v & 0x80;
                if (!enabled) step = 0;
                break;
            default: break;
        }
    }
    void clock(int shift) {
        if (!enabled || --timer) return;
        step = (step + 1) & 0x0F;
        timer = static_cast<uint16_t>((period >> shift) + 1);
    }
    int output() const { return !enabled ? 0 : ignoreDuty || step <= duty ? volume : 0; }
};

struct Vrc6Saw {
    uint8_t rate = 0, accumulator = 0, step = 0;
    bool enabled = false;
    uint16_t period = 0, timer = 1;

    template <class Ar>
    void io(Ar& ar) {
        ar(rate, accumulator, step, enabled, period, timer);
    }
    void write(int reg, uint8_t v) {
        switch (reg) {
            case 0: rate = v & 0x3F; break;
            case 1: period = static_cast<uint16_t>((period & 0xF00) | v); break;
            case 2:
                period = static_cast<uint16_t>((period & 0xFF) | (v & 0x0F) << 8);
                enabled = v & 0x80;
                if (!enabled) accumulator = step = 0;
                break;
            default: break;
        }
    }
    void clock(int shift) {
        if (!enabled || --timer) return;
        step = static_cast<uint8_t>((step + 1) % 14);
        timer = static_cast<uint16_t>((period >> shift) + 1);
        if (step == 0) accumulator = 0;
        else if (!(step & 1)) accumulator = static_cast<uint8_t>(accumulator + rate);
    }
    int output() const { return enabled ? accumulator >> 3 : 0; }
};

// 24, 26: VRC6 (26 swaps A0 and A1). A 16 KB and an 8 KB PRG bank, eight 1 KB CHR
// banks, the VRC IRQ and its sound.
class Vrc6 : public Mapper {
public:
    explicit Vrc6(bool swapped) : swapped_(swapped) {}
    bool hasAudio() const override { return true; }

    void reset() override {
        Mapper::reset();
        chrRegs_.fill(0);
        control_ = 0;
        irq_ = VrcIrq{};
        pulse_[0] = pulse_[1] = Vrc6Pulse{};
        saw_ = Vrc6Saw{};
        halt_ = false;
        shift_ = 0;
        setPrg16(0, 0);
        setPrg8(2, 0);
        setPrg8(3, -1);
        update();
    }
    uint8_t cpuRead(uint16_t a, uint8_t openBus) override {
        if (a >= 0x6000 && a < 0x8000 && !(control_ & 0x80)) return openBus;
        return Mapper::cpuRead(a, openBus);
    }
    void cpuWrite(uint16_t a, uint8_t v) override {
        if (a < 0x8000) {
            if (control_ & 0x80) Mapper::cpuWrite(a, v);
            return;
        }
        int reg = a & 3;
        if (swapped_) reg = (reg >> 1) | (reg & 1) << 1;
        switch (a & 0xF000) {
            case 0x8000: setPrg16(0, v & 0x0F); break;
            case 0x9000:
                if (reg == 3) {
                    halt_ = v & 1;
                    shift_ = v & 4 ? 8 : v & 2 ? 4 : 0;
                } else {
                    pulse_[0].write(reg, v);
                }
                break;
            case 0xA000: pulse_[1].write(reg, v); break;
            case 0xB000:
                if (reg == 3) {
                    control_ = v;
                    update();
                } else {
                    saw_.write(reg, v);
                }
                break;
            case 0xC000: setPrg8(2, v & 0x1F); break;
            case 0xD000: chrRegs_[static_cast<size_t>(reg)] = v, update(); break;
            case 0xE000: chrRegs_[static_cast<size_t>(4 + reg)] = v, update(); break;
            default:  // F000
                if (reg == 0) irq_.latch = v;
                else if (reg == 1) irq_.control(v);
                else if (reg == 2) irq_.acknowledge();
                break;
        }
    }
    void cpuClock() override {
        irq_.clock();
        if (!halt_) {
            pulse_[0].clock(shift_);
            pulse_[1].clock(shift_);
            saw_.clock(shift_);
        }
    }
    bool irq() const override { return irq_.pending; }
    float audio() const override {
        // A pulse at full volume about as loud as one of the APU's.
        return static_cast<float>(pulse_[0].output() + pulse_[1].output() + saw_.output()) * 0.0095f;
    }

protected:
    template <class Ar>
    void state(Ar& ar) {
        ar(chrRegs_, control_, halt_, shift_);
        irq_.io(ar);
        pulse_[0].io(ar);
        pulse_[1].io(ar);
        saw_.io(ar);
    }
    void saveExtra(StateWriter& w) override { state(w); }
    void loadExtra(StateReader& r) override { state(r); }

private:
    void update() {
        // B003: the CHR layout (bits 0-1, with bit 5 making the 2 KB banks' halves) and
        // the mirroring (bits 2-3). CHR ROM as nametables (bit 4) is left out: no game uses it.
        const int mask = control_ & 0x20 ? 0xFE : 0xFF, half = control_ & 0x20 ? 1 : 0;
        auto r = [this](int i) { return static_cast<int>(chrRegs_[static_cast<size_t>(i)]); };
        switch (control_ & 3) {
            case 0:
                for (int i = 0; i < 8; ++i) setChr1(i, r(i));
                break;
            case 1:
                for (int i = 0; i < 4; ++i) setChr1(i * 2, r(i) & mask), setChr1(i * 2 + 1, (r(i) & mask) | half);
                break;
            default:
                for (int i = 0; i < 4; ++i) setChr1(i, r(i));
                setChr1(4, r(4) & mask), setChr1(5, (r(4) & mask) | half);
                setChr1(6, r(5) & mask), setChr1(7, (r(5) & mask) | half);
                break;
        }
        static const Mirroring m[4] = {Mirroring::Vertical, Mirroring::Horizontal, Mirroring::SingleA,
                                       Mirroring::SingleB};
        setMirroring(m[(control_ >> 2) & 3]);
    }

    bool swapped_;
    std::array<uint8_t, 8> chrRegs_{};
    uint8_t control_ = 0;
    VrcIrq irq_;
    Vrc6Pulse pulse_[2];
    Vrc6Saw saw_;
    bool halt_ = false;
    uint8_t shift_ = 0;
};


// 85: VRC7. Three 8 KB PRG banks, eight 1 KB CHR banks, the VRC IRQ, and a cut-down
// OPLL (YM2413) with its own 15 instruments and 6 channels: ymfm's DS1001. VRC7a
// (Lagrange Point) puts its second registers on A4, VRC7b (Tiny Toon Adventures 2) on A3.
class Vrc7 : public Mapper {
public:
    bool hasAudio() const override { return true; }

    void reset() override {
        Mapper::reset();
        irq_ = VrcIrq{};
        control_ = 0;
        fm_.chip.reset();
        sampleCycles_ = 0;
        sample_ = 0;
        setPrg8(0, 0), setPrg8(1, 0), setPrg8(2, 0), setPrg8(3, -1);
        setMirroring(Mirroring::Vertical);
    }
    uint8_t cpuRead(uint16_t a, uint8_t openBus) override {
        if (a >= 0x6000 && a < 0x8000 && !(control_ & 0x80)) return openBus;
        return Mapper::cpuRead(a, openBus);
    }
    void cpuWrite(uint16_t a, uint8_t v) override {
        if (a < 0x8000) {
            if (control_ & 0x80) Mapper::cpuWrite(a, v);
            return;
        }
        const int second = (a & 0x18) ? 1 : 0;
        switch (a & 0xF000) {
            case 0x8000: setPrg8(second, v & 0x3F); break;
            case 0x9000:
                if ((a & 0x30) == 0x10) fm_.chip.write_address(v);
                else if ((a & 0x30) == 0x30) fm_.chip.write_data(v);
                else if (!second) setPrg8(2, v & 0x3F);
                break;
            case 0xA000: case 0xB000: case 0xC000: case 0xD000:
                setChr1(((a >> 12) - 0xA) * 2 + second, v);
                break;
            case 0xE000:
                if (second) {
                    irq_.latch = v;
                } else {
                    control_ = v;
                    static const Mirroring m[4] = {Mirroring::Vertical, Mirroring::Horizontal, Mirroring::SingleA,
                                                   Mirroring::SingleB};
                    setMirroring(m[v & 3]);
                    if (v & 0x40) fm_.chip.reset();  // the sound held in reset
                }
                break;
            default:  // F000
                if (second) irq_.acknowledge();
                else irq_.control(v);
                break;
        }
    }
    void cpuClock() override {
        irq_.clock();
        // The OPLL runs off the 3.58 MHz colour clock: a sample every 72 of its clocks,
        // 36 of the processor's.
        if (++sampleCycles_ < 36) return;
        sampleCycles_ = 0;
        if (control_ & 0x40) {
            sample_ = 0;
            return;
        }
        ymfm::ds1001::output_data out;
        fm_.chip.generate(&out, 1);
        sample_ = out.data[0] + (ymfm::ds1001::OUTPUTS > 1 ? out.data[ymfm::ds1001::OUTPUTS - 1] : 0);
    }
    bool irq() const override { return irq_.pending; }
    float audio() const override { return static_cast<float>(sample_) * kFmScale; }

protected:
    template <class Ar>
    void state(Ar& ar) {
        ar(control_, sampleCycles_, sample_);
        irq_.io(ar);
    }
    void saveExtra(StateWriter& w) override {
        state(w);
        std::vector<uint8_t> fm;
        ymfm::ymfm_saved_state st(fm, true);
        fm_.chip.save_restore(st);
        w(fm);
    }
    void loadExtra(StateReader& r) override {
        state(r);
        std::vector<uint8_t> fm;
        r(fm);
        std::vector<uint8_t> current;
        ymfm::ymfm_saved_state now(current, true);
        fm_.chip.save_restore(now);
        if (fm.size() != current.size()) return;  // another ymfm version: the sound starts over
        ymfm::ymfm_saved_state st(fm, false);
        fm_.chip.save_restore(st);
    }

private:
    // A channel at full volume about as loud as one of the APU's pulses.
    static constexpr float kFmScale = 1.0f / 40000.0f;
    struct Fm : ymfm::ymfm_interface {
        ymfm::ds1001 chip{*this};
    };
    VrcIrq irq_;
    uint8_t control_ = 0, sampleCycles_ = 0;
    int32_t sample_ = 0;
    Fm fm_;
};

}  // namespace

std::unique_ptr<Mapper> makeVrc(int mapper, int submapper) {
    switch (mapper) {
        case 21: case 22: case 23: case 25: return std::make_unique<Vrc24>(mapper, submapper);
        case 24: return std::make_unique<Vrc6>(false);
        case 26: return std::make_unique<Vrc6>(true);
        case 73: return std::make_unique<Vrc3>();
        case 75: return std::make_unique<Vrc1>();
        case 85: return std::make_unique<Vrc7>();
        default: return nullptr;
    }
}

}  // namespace plumnin::nes
