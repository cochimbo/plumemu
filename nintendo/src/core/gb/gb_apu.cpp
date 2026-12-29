#include "gb_apu.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace plumnin::gb {

namespace {

const uint8_t kDuty[4][8] = {
    {0, 0, 0, 0, 0, 0, 0, 1}, {1, 0, 0, 0, 0, 0, 0, 1}, {1, 0, 0, 0, 0, 1, 1, 1}, {0, 1, 1, 1, 1, 1, 1, 0}};

// What reads of FF10-FF3F give in the bits that cannot be read.
const uint8_t kReadMask[0x30] = {
    0x80, 0x3F, 0x00, 0xFF, 0xBF,  // NR10-NR14
    0xFF, 0x3F, 0x00, 0xFF, 0xBF,  // -, NR21-NR24
    0x7F, 0xFF, 0x9F, 0xFF, 0xBF,  // NR30-NR34
    0xFF, 0xFF, 0x00, 0x00, 0xBF,  // -, NR41-NR44
    0x00, 0x00, 0x70,              // NR50-NR52
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// One shift of the noise LFSR; the 7-bit mode also feeds bit 6.
void shiftLfsr(uint16_t& lfsr, bool narrow) {
    const uint16_t x = (lfsr ^ (lfsr >> 1)) & 1;
    lfsr = static_cast<uint16_t>((lfsr >> 1) | x << 14);
    if (narrow) lfsr = static_cast<uint16_t>((lfsr & ~0x40) | x << 6);
}

}  // namespace

void Apu::resetGba() {
    reset(true);
    gba_ = true;
    // Its BIOS leaves the chip off, with every register clear.
    for (uint16_t a = 0xFF10; a <= 0xFF25; ++a) write(a, 0);
    write(0xFF26, 0);
    sq_[0] = sq_[1] = Square{};
    std::memset(gbaWave_, 0, sizeof gbaWave_);
    waveBank_ = 0;
    waveDouble_ = wave75_ = false;
    psgQuarters_ = 4;
    extL_ = extR_ = 0;
    // Its mix holds more: the four channels at most a quarter of it each side.
    outGain_ = 30.0;
}

void Apu::reset(bool color) {
    color_ = color;
    gba_ = false;
    wave75_ = waveDouble_ = false;
    waveBank_ = 0;
    psgQuarters_ = 4;
    extL_ = extR_ = 0;
    outGain_ = 60.0;
    sq_[0] = sq_[1] = Square{};
    wave_ = Wave{};
    noise_ = Noise{};
    std::memset(regs_, 0, sizeof regs_);
    power_ = true;
    seqStep_ = 0;
    nr50_ = nr51_ = 0;
    // The wave RAM's contents at power on: the Color's pattern; the Game Boy's are random.
    static const uint8_t dmgWave[16] = {0x84, 0x40, 0x43, 0xAA, 0x2D, 0x78, 0x92, 0x3C,
                                        0x60, 0x59, 0x59, 0xB0, 0x34, 0xB8, 0x2E, 0xDA};
    for (int i = 0; i < 16; ++i) waveRam_[i] = color ? (i & 1 ? 0xFF : 0x00) : dmgWave[i];
    // The registers the boot ROM leaves.
    struct Register {
        uint16_t address;
        uint8_t value;
    };
    static const Register boot[] = {
        {0xFF10, 0x80}, {0xFF11, 0xBF}, {0xFF12, 0xF3}, {0xFF13, 0xFF}, {0xFF14, 0x3F}, {0xFF16, 0x3F},
        {0xFF17, 0x00}, {0xFF18, 0xFF}, {0xFF19, 0x3F}, {0xFF1A, 0x7F}, {0xFF1B, 0xFF}, {0xFF1C, 0x9F},
        {0xFF1D, 0xFF}, {0xFF1E, 0x3F}, {0xFF20, 0xFF}, {0xFF21, 0x00}, {0xFF22, 0x00}, {0xFF23, 0x3F},
        {0xFF24, 0x77}, {0xFF25, 0xF3}};
    for (const auto& [a, v] : boot) write(a, v);
    // The boot sound played on the first channel and has faded out.
    sq_[0].on = true;
    sq_[0].volume = 0;
    acc_[0] = acc_[1] = 0;
    accCycles_ = 0;
    sampleClock_ = 0;
    dcL_ = dcR_ = 0;
    samples_.clear();
}

void Apu::sweepStep() {
    const uint8_t nr10 = regs_[0];
    if (!(nr10 & 0x70) || sweep_.counter != 7) return;
    Square& s = sq_[0];
    if (nr10 & 7) s.freq = (sweep_.addend + sweep_.shadow + (nr10 & 8 ? 1 : 0)) & 0x7FF;
    if (sweep_.hold == 0) sweep_.addend = s.freq >> (nr10 & 7);
    sweep_.calc = nr10 & 7;
    sweep_.reload = 1 + (1 ^ ((clocks_ >> 1) & 1));
    sweep_.unshifted = !(nr10 & 7);
    sweep_.counter = ((nr10 >> 4) & 7) ^ 7;
    if (sweep_.calc == 0) sweep_.instant = true;
}

void Apu::sweepDone() {
    const uint8_t nr10 = regs_[0];
    if (sweep_.hold == 0) sweep_.shadow = sq_[0].freq;
    if (nr10 & 8) sweep_.addend ^= 0x7FF;
    if (sweep_.shadow + sweep_.addend > 0x7FF && !(nr10 & 8)) sq_[0].on = false;
    sweep_.completed = sweep_.addend;
}

void Apu::sweepTicks(int ticks) {
    const int lf = 1 ^ ((clocks_ >> 1) & 1);
    int cycles = ticks / 2 + ((ticks & 1) && !lf ? 1 : 0);
    if (sweep_.reload > cycles) {
        sweep_.reload -= cycles;
        cycles = 0;
    } else {
        if (sweep_.reload && !sweep_.calc && sweep_.instant) sweepDone();
        sweep_.instant = false;
        cycles -= sweep_.reload;
        sweep_.reload = 0;
    }
    if (sweep_.calc && ((regs_[0] & 7) || sweep_.unshifted)) {
        if (sweep_.calc > cycles) {
            sweep_.calc -= cycles;
        } else {
            sweep_.calc = 0;
            sweepDone();
        }
    }
    sweep_.hold = sweep_.hold > ticks ? sweep_.hold - ticks : 0;
}

void Apu::frameSequencerClock() {
    if (!power_) return;
    // Switched on while the counter's bit was high: the first step is lost and the next
    // one repeats the count (SameBoy's figures).
    if (skipStep_ == 2) {
        skipStep_ = 1;
        return;
    }
    uint8_t step = seqStep_;
    if (skipStep_) {
        skipStep_ = 0;
        step = (seqStep_ - 1) & 7;
    } else {
        seqStep_ = (seqStep_ + 1) & 7;
    }
    auto length = [](bool lengthOn, int& len, bool& on) {
        if (lengthOn && len > 0 && --len == 0) on = false;
    };
    if (!(step & 1)) {
        for (auto& s : sq_) length(s.lengthOn, s.length, s.on);
        length(wave_.lengthOn, wave_.length, wave_.on);
        length(noise_.lengthOn, noise_.length, noise_.on);
    }
    if (step == 2 || step == 6) {
        sweep_.counter = (sweep_.counter + 1) & 7;
        sweepStep();
    }
    if (step == 6) {
        for (auto& s : sq_)
            if (!s.env.clock) s.env.countdown = (s.env.countdown - 1) & 7;
        if (!noise_.env.clock) noise_.env.countdown = (noise_.env.countdown - 1) & 7;
    }
    for (auto& s : sq_)
        if (s.env.clock) envelopeTick(s.env, s.volume, s.nrx2);
    if (noise_.env.clock) envelopeTick(noise_.env, noise_.volume, noise_.nr42);
}

void Apu::frameSequencerSecondary() {
    if (!power_) return;
    auto raise = [](Envelope& e, uint8_t volume, uint8_t nrx2) {
        if (e.countdown) return;
        if (!e.clock) {
            e.clock = true;
            e.shouldLock = (volume == 15 && (nrx2 & 8)) || (volume == 0 && !(nrx2 & 8));
        }
        e.countdown = nrx2 & 7;
    };
    for (auto& s : sq_)
        if (s.on) raise(s.env, s.volume, s.nrx2);
    if (noise_.on) raise(noise_.env, noise_.volume, noise_.nr42);
}

void Apu::envelopeTick(Envelope& e, uint8_t& volume, uint8_t nrx2) {
    e.clock = false;
    e.locked |= e.shouldLock;
    if (e.locked || !(nrx2 & 7)) return;
    volume = (volume + (nrx2 & 8 ? 1 : -1)) & 0xF;
}

// Writing NRx2 while the channel plays: the "zombie mode" glitches (SameBoy's Color D/E).
void Apu::envelopeWrite(Envelope& e, uint8_t& volume, uint8_t value, uint8_t old) {
    if (e.clock) e.countdown = value & 7;
    bool tick = (value & 7) && !(old & 7) && !e.locked;
    if ((value & 0xF) == 8 && (old & 0xF) == 8 && !e.locked) tick = true;
    if ((value ^ old) & 8) {
        if (value & 8) {
            if (!(old & 7) && !e.locked) volume ^= 0xF;
            else volume = (0xE - volume) & 0xF;
            tick = false;
        } else {
            volume = (0x10 - volume) & 0xF;
        }
    }
    if (tick) {
        volume = (volume + (value & 8 ? 1 : -1)) & 0xF;
    } else if (!(value & 7) && e.clock) {
        e.clock = false;
        e.locked |= e.shouldLock;
    }
}

void Apu::trigger(int ch) {
    ++triggers_[ch];
    if (ch < 2) {
        Square& s = sq_[ch];
        // The first step comes a little after a full period (SameBoy's figures, in 2 MHz
        // ticks: 6 less the 1 MHz phase from silence, 4 less it when already playing; at
        // the Color's double speed, fitted to Gambatte's tests). Until that step a channel
        // that was silent outputs nothing.
        const int lf = 1 ^ ((clocks_ >> 1) & 1);
        const int delay = lastRun_ == 2 ? 8 : s.on ? 6 - 2 * lf : 10 - 2 * lf;
        s.timer = (2048 - s.freq) * 4 + delay;
        const bool wasOn = s.on;
        if (!s.on) s.quiet = true;
        s.on = s.dac;
        s.volume = s.envInit;
        s.env = Envelope{};
        s.env.countdown = s.nrx2 & 7;
        if (ch == 0) {
            const uint8_t nr10 = regs_[0];
            sweep_.instant = false;
            sweep_.shadow = 0;
            sweep_.completed = 0;
            if (nr10 & 7) {
                sweep_.calc = nr10 & 7;
                sweep_.reload = 2 + (wasOn ? 0 : 1);
                sweep_.unshifted = false;
                sweep_.addend = s.freq >> (nr10 & 7);
            } else {
                sweep_.addend = 0;
            }
            sweep_.hold = 4 - lf;
            sweep_.counter = ((nr10 >> 4) & 7) ^ 7;
        }
    } else if (ch == 2) {
        // The Game Boy's bug: retriggered just as it reads a sample, the channel
        // overwrites the start of the wave RAM with the bytes around the one it reads.
        if (!color_ && wave_.on && wave_.timer <= 2) {
            const int at = ((wave_.pos + 1) >> 1) & 15;
            if (at < 4) waveRam_[0] = waveRam_[at];
            else std::memmove(waveRam_, waveRam_ + (at & ~3), 4);
        }
        wave_.on = wave_.dac;
        wave_.timer = (2048 - wave_.freq) * 2 + 6;
        wave_.pos = 0;
        wave_.loaded = 0;
    } else {
        noiseTrigger();
        noise_.on = noise_.dac;
        noise_.volume = noise_.envInit;
        noise_.env = Envelope{};
        noise_.env.countdown = noise_.nr42 & 7;
    }
}

// NRx4's length enable, with the extra clock it gets when enabled in the half of the
// frame sequencer's period that does not clock lengths, and the trigger.
void Apu::lengthWrite(bool& lengthOn, int& length, bool& on, uint8_t value, int max) {
    const bool was = lengthOn;
    lengthOn = value & 0x40;
    const bool extra = seqStep_ & 1;
    if (extra && !was && lengthOn && length > 0 && --length == 0 && !(value & 0x80)) on = false;
    if ((value & 0x80) && length == 0) {
        length = max;
        if (lengthOn && extra) --length;
    }
}

// The Game Boy reaches the wave RAM while channel 3 plays only within 2 clocks of the
// channel reading a sample.
bool Apu::waveJustRead() const {
    if (!wave_.loaded) return false;
    const int ago = wave_.loaded - wave_.timer;
    return ago >= 0 && ago < 2;
}

void Apu::registers(uint8_t out[0x30]) const {
    for (int i = 0; i < 0x30; ++i) out[i] = regs_[i];
    for (int i = 0; i < 16; ++i) out[0x20 + i] = waveRam_[i];
    out[0x16] = power_ ? 0x80 : 0x00;
}

uint8_t Apu::read(uint16_t address) const {
    if (address >= 0xFF30) {
        // The Advance's: the bank that is not being played.
        if (gba_) return gbaWave_[((waveBank_ ^ 1) * 16 + (address - 0xFF30)) & 31];
        if (!wave_.on) return waveRam_[address - 0xFF30];
        // While it plays, the wave RAM answers with the byte the channel is reading; the
        // Game Boy's only in the moment it reads it.
        if (color_ || waveJustRead()) return waveRam_[wave_.pos >> 1];
        return 0xFF;
    }
    const int r = address - 0xFF10;
    if (address == 0xFF26) {
        return static_cast<uint8_t>((power_ ? 0x80 : 0) | 0x70 | (sq_[0].on ? 1 : 0) | (sq_[1].on ? 2 : 0) |
                                    (wave_.on ? 4 : 0) | (noise_.on ? 8 : 0));
    }
    return regs_[r] | kReadMask[r];
}

void Apu::write(uint16_t address, uint8_t value) {
    if (address >= 0xFF30) {
        if (gba_) {
            gbaWave_[((waveBank_ ^ 1) * 16 + (address - 0xFF30)) & 31] = value;
            return;
        }
        if (!wave_.on) waveRam_[address - 0xFF30] = value;
        else if (color_ || waveJustRead()) waveRam_[wave_.pos >> 1] = value;
        return;
    }
    const int r = address - 0xFF10;
    if (address == 0xFF26) {
        const bool on = value & 0x80;
        if (power_ && !on) {
            // Switched off: every register clears, but the Game Boy keeps the lengths.
            for (uint16_t a = 0xFF10; a <= 0xFF25; ++a) write(a, 0);
            for (int i = 0; i < 2; ++i) {
                const int len = sq_[i].length;
                sq_[i] = Square{};
                sweep_ = Sweep{};
                if (!color_) sq_[i].length = len;
            }
            const int wl = wave_.length, nl = noise_.length;
            wave_ = Wave{};
            noise_ = Noise{};
            if (!color_) wave_.length = wl, noise_.length = nl;
            std::memset(regs_, 0, 0x16);
            nr50_ = nr51_ = 0;
        } else if (!power_ && on) {
            seqStep_ = divHigh_ ? 1 : 0;
            skipStep_ = divHigh_ ? 2 : 0;
            alignment_ = 0;  // the noise divider's 2 MHz phase starts with the chip
        }
        power_ = on;
        return;
    }
    if (!power_) {
        // Only the lengths can be written while it is off, and only on the Game Boy.
        if (color_) return;
        if (r == 0x01 || r == 0x06) sq_[r / 5].length = 64 - (value & 63);
        else if (r == 0x0B) wave_.length = 256 - value;
        else if (r == 0x10) noise_.length = 64 - (value & 63);
        return;
    }
    const uint8_t oldNr10 = regs_[0];
    regs_[r] = value;
    switch (r) {
        case 0x00: {
            // Written while the shifter runs: SameBoy's Color E glitches.
            const uint8_t was = oldNr10;
            if (sweep_.calc || sweep_.reload) {
                if (sweep_.reload == 2) {
                    sweep_.calc = value & 7;
                    if (!sweep_.calc) sweep_.reload = 0;
                }
                const int lf = 1 ^ ((clocks_ >> 1) & 1);
                if ((value & 7) && !(was & 7) && !lf && sweep_.calc > 1 && --sweep_.calc == 0) sweepDone();
            }
            Square& s = sq_[0];
            s.sweepPeriod = (value >> 4) & 7;
            s.sweepDown = value & 8;
            s.sweepShift = value & 7;
            if (sweep_.shadow + sweep_.completed + ((was & 8) ? 1 : 0) > 0x7FF && !(value & 8)) s.on = false;
            sweepStep();
            break;
        }
        case 0x01:
        case 0x06: {
            Square& s = sq_[r / 5];
            s.duty = value >> 6;
            s.length = 64 - (value & 63);
            break;
        }
        case 0x02:
        case 0x07: {
            Square& s = sq_[r / 5];
            if (s.on && (value & 0xF8)) envelopeWrite(s.env, s.volume, value, s.nrx2);
            s.nrx2 = value;
            s.envInit = value >> 4;
            s.envUp = value & 8;
            s.envPeriod = value & 7;
            s.dac = value & 0xF8;
            if (!s.dac) s.on = false;
            break;
        }
        case 0x03:
        case 0x08: {
            Square& s = sq_[r / 5];
            s.freq = static_cast<uint16_t>((s.freq & 0x700) | value);
            break;
        }
        case 0x04:
        case 0x09: {
            const int ch = r / 5;
            Square& s = sq_[ch];
            s.freq = static_cast<uint16_t>((s.freq & 0xFF) | (value & 7) << 8);
            lengthWrite(s.lengthOn, s.length, s.on, value, 64);
            if (value & 0x80) trigger(ch);
            break;
        }
        case 0x0A:
            if (gba_) {
                waveDouble_ = value & 0x20;
                waveBank_ = (value >> 6) & 1;
            }
            wave_.dac = value & 0x80;
            if (!wave_.dac) wave_.on = false;
            break;
        case 0x0B: wave_.length = 256 - value; break;
        case 0x0C:
            wave_.level = (value >> 5) & 3;
            wave75_ = gba_ && (value & 0x80);
            break;
        case 0x0D: wave_.freq = static_cast<uint16_t>((wave_.freq & 0x700) | value); break;
        case 0x0E:
            wave_.freq = static_cast<uint16_t>((wave_.freq & 0xFF) | (value & 7) << 8);
            lengthWrite(wave_.lengthOn, wave_.length, wave_.on, value, 256);
            if (value & 0x80) trigger(2);
            break;
        case 0x10: noise_.length = 64 - (value & 63); break;
        case 0x11:
            if (noise_.on && (value & 0xF8)) envelopeWrite(noise_.env, noise_.volume, value, noise_.nr42);
            noise_.nr42 = value;
            noise_.envInit = value >> 4;
            noise_.envUp = value & 8;
            noise_.envPeriod = value & 7;
            noise_.dac = value & 0xF8;
            if (!noise_.dac) {
                if (noise_.on && (noise_.nr43 & 7)) {
                    if (noise_.countdown <= 2) noise_.counter = (noise_.counter + 1) & 0x3FFF;
                    noise_.background = false;
                }
                noise_.on = false;
                noise_.counting = false;
            }
            break;
        case 0x12: noise_.nr43 = value; break;
        case 0x13:
            lengthWrite(noise_.lengthOn, noise_.length, noise_.on, value, 64);
            if (value & 0x80) trigger(3);
            break;
        case 0x14: nr50_ = value; break;
        case 0x15: nr51_ = value; break;
        default: break;
    }
}

void Apu::musicVoice(int ch, SynthMusic::VoiceState& out) const {
    using Kind = SynthMusic::Kind;
    out = {};
    out.triggers = triggers_[ch];
    if (!power_) return;
    const bool left = nr51_ & (0x10 << ch), right = nr51_ & (0x01 << ch);
    if (!left && !right) return;
    out.pan = left == right ? 64 : left ? 16 : 111;
    if (ch < 2) {
        const Square& s = sq_[ch];
        out.sounding = s.on && s.dac;
        out.note = SynthMusic::noteOf(131072.0 / (2048 - s.freq));
        out.amplitude = s.volume / 15.0;
        out.duty = s.duty;
        // The instrument: its duty and how its envelope goes, not its starting volume.
        // And its sweep, where it slides (the first channel's): the games' sound effects sweep,
        // their music hardly ever. (Without one, the same as ever.)
        const bool sweeps = ch == 0 && s.sweepShift && s.sweepPeriod;
        const uint8_t key[3] = {s.duty, static_cast<uint8_t>(s.nrx2 & 0x0F),
                                static_cast<uint8_t>(0x80 | (s.sweepDown ? 0x40 : 0) | s.sweepPeriod << 3 | s.sweepShift)};
        out.fingerprint = SynthMusic::fingerprint(Kind::Pulse, SynthMusic::hash(key, sweeps ? 3 : 2));
    } else if (ch == 2) {
        static const double kLevel[4] = {0, 1, 0.5, 0.25};
        out.sounding = wave_.on && wave_.dac;
        out.note = SynthMusic::noteOf(65536.0 / (2048 - wave_.freq));
        out.amplitude = kLevel[wave_.level];
        out.fingerprint = SynthMusic::fingerprint(Kind::Wave, SynthMusic::hash(waveRam_, 16));
        static thread_local uint8_t samples[32];
        for (int i = 0; i < 16; ++i) {
            samples[i * 2] = waveRam_[i] >> 4;
            samples[i * 2 + 1] = waveRam_[i] & 15;
        }
        out.wave = samples;
    } else {
        out.sounding = noise_.on && noise_.dac;
        out.amplitude = noise_.volume / 15.0;
        // How high it is: 524288 / divisor / 2^(shift + 1) Hz, from 2 Hz to 1 MHz.
        const int r = noise_.nr43 & 7;
        const double hz = 524288.0 / (r ? r : 0.5) / (2 << (noise_.nr43 >> 4));
        out.noise = std::clamp(static_cast<int>((std::log2(hz) - 8) * 15 / 12), 0, 15);
        const uint8_t key[2] = {noise_.nr43, static_cast<uint8_t>(noise_.nr42 & 0x0F)};
        out.fingerprint = SynthMusic::fingerprint(Kind::Noise, SynthMusic::hash(key, 2));
    }
}

std::vector<uint32_t> Apu::effectFingerprints() {
    std::vector<uint32_t> out;
    for (int nr43 = 0; nr43 < 256; ++nr43)
        for (int low = 0; low < 16; ++low) {
            const uint8_t key[2] = {static_cast<uint8_t>(nr43), static_cast<uint8_t>(low)};
            out.push_back(SynthMusic::fingerprint(SynthMusic::Kind::Noise, SynthMusic::hash(key, 2)));
        }
    // (As musicVoice makes them.)
    for (int duty = 0; duty < 4; ++duty)
        for (int low = 0; low < 16; ++low)
            for (int down = 0; down < 2; ++down)
                for (int period = 1; period < 8; ++period)
                    for (int shift = 1; shift < 8; ++shift) {
                        const uint8_t key[3] = {static_cast<uint8_t>(duty), static_cast<uint8_t>(low),
                                                static_cast<uint8_t>(0x80 | (down ? 0x40 : 0) | period << 3 | shift)};
                        out.push_back(SynthMusic::fingerprint(SynthMusic::Kind::Pulse, SynthMusic::hash(key, 3)));
                    }
    return out;
}

// The noise channel's divider (SameBoy's model): a 14-bit counter steps every 4r ticks
// of 2 MHz (2 for r = 0) and the LFSR shifts when bit s of it rises. The counter keeps
// running between notes, and a trigger reloads its countdown with offsets that depend
// on the phase of the 2 MHz and 1 MHz clocks.
void Apu::noiseTicks(int ticks) {
    alignment_ += ticks;
    if (!noise_.counting && !noise_.background) return;
    const int divisor = (noise_.nr43 & 7) ? (noise_.nr43 & 7) << 2 : 2;
    if (noise_.countdown == 0) noise_.countdown = divisor;
    int left = ticks;
    while (left >= noise_.countdown) {
        left -= noise_.countdown;
        noise_.countdown = divisor;
        const uint16_t mask = static_cast<uint16_t>(1u << (noise_.nr43 >> 4));
        const bool before = noise_.counter & mask;
        noise_.counter = (noise_.counter + 1) & 0x3FFF;
        noise_.didStep = true;
        if ((noise_.counter & mask) && !before && noise_.on) shiftLfsr(noise_.lfsr, noise_.nr43 & 8);
    }
    noise_.countdown -= left;
}

void Apu::noiseTrigger() {
    // SameBoy's Color E figures.
    const uint32_t al = alignment_;
    Noise& n = noise_;
    n.counting = n.dac;
    const bool wasDacOff = n.startedDacOff;
    n.startedDacOff = !n.counting;
    int divisor = n.nr43 & 7;
    const bool wasBackground = n.background;
    n.background = true;
    bool instant = false, div1Glitch = false;
    if (divisor > 1 && n.countdown == 1) {
        n.counter = (n.counter + 1) & 0x3FFF;
    } else if (n.countdown == 2 && (al & 3) == 0 && n.on) {
        if (divisor == 0) {
            divisor = 8;
        } else if (divisor == 1) {
            if (!n.didStep) div1Glitch = true;
            const uint16_t mask = static_cast<uint16_t>(1u << (n.nr43 >> 4));
            const bool before = n.counter & mask;
            n.counter = (n.counter + 1) & 0x3FFF;
            if ((n.counter & mask) && !before) instant = true;
        }
    }
    int c = divisor == 0 ? 6 : divisor * 4 + 6;
    if (al & 1) {
        if (!divisor) {
            c += wasBackground ? -1 : 1;
        } else if (al & 2) {
            c += divisor == 1 && !n.on ? 1 : -3;
        } else {
            c -= 1;
            if (divisor == 1 && n.on) c -= 4;
        }
    } else if (divisor) {
        if (al & 2) c -= 2;
        else if (divisor > 1) c -= 4;
        else if (divisor == 1 && n.on && !(n.nr43 & 0xF0)) c -= 4;
    }
    if (divisor > 1) {
        if (!n.counting && !(al & 3)) c += 4;
    } else if (wasBackground && !n.on && !(al & 3)) {
        if (divisor == 0) {
            if (wasDacOff) c += 28;
        } else {
            c -= 4;
        }
    }
    if (div1Glitch) c -= 4;
    n.countdown = c;
    n.lfsr = !divisor && n.on && (al & 3) == 3 ? static_cast<uint16_t>(~0x0055 & 0x7FFF) : 0x7FFF;
    if (instant) shiftLfsr(n.lfsr, n.nr43 & 8);
}

void Apu::run(int cycles) {
    clocks_ += cycles;
    lastRun_ = cycles;
    if (power_) sweepTicks(cycles / 2);
    for (auto& s : sq_) {
        if (!s.on) continue;
        s.timer -= cycles;
        while (s.timer <= 0) {
            s.timer += (2048 - s.freq) * 4;
            s.step = (s.step + 1) & 7;
            s.quiet = false;
        }
    }
    if (wave_.on) {
        wave_.timer -= cycles;
        while (wave_.timer <= 0) {
            wave_.loaded = (2048 - wave_.freq) * 2;
            wave_.timer += wave_.loaded;
            uint8_t b;
            if (gba_) {
                // One bank of 32 samples, or both one after the other from the one chosen.
                wave_.pos = static_cast<uint8_t>((wave_.pos + 1) & (waveDouble_ ? 63 : 31));
                b = gbaWave_[((waveBank_ * 32 + wave_.pos) & 63) >> 1];
            } else {
                wave_.pos = (wave_.pos + 1) & 31;
                b = waveRam_[wave_.pos >> 1];
            }
            wave_.sample = wave_.pos & 1 ? (b & 0x0F) : (b >> 4);
        }
    }
    noiseTicks(cycles / 2);
    mix(cycles);
}

uint8_t Apu::pcm(int pair) const {
    if (!power_) return 0;
    if (pair == 0) {
        auto square = [](const Square& s) { return s.on && !s.quiet && kDuty[s.duty][s.step] ? s.volume : 0; };
        return static_cast<uint8_t>(square(sq_[1]) << 4 | square(sq_[0]));
    }
    static const int shift[4] = {4, 0, 1, 2};
    const int wave = wave_.on ? wave_.sample >> shift[wave_.level] : 0;
    const int noise = noise_.on && !(noise_.lfsr & 1) ? noise_.volume : 0;
    return static_cast<uint8_t>(noise << 4 | wave);
}

void Apu::mix(int cycles) {
    int left = 0, right = 0;
    if (power_) {
        int out[4];
        for (int i = 0; i < 2; ++i) {
            const Square& s = sq_[i];
            const int d = s.on && !s.quiet && kDuty[s.duty][s.step] ? s.volume : 0;
            out[i] = s.dac ? 2 * d - 15 : 0;
        }
        {
            static const int shift[4] = {4, 0, 1, 2};
            const int d = !wave_.on ? 0 : wave75_ ? wave_.sample * 3 / 4 : wave_.sample >> shift[wave_.level];
            out[2] = wave_.dac ? 2 * d - 15 : 0;
        }
        {
            const int d = noise_.on && !(noise_.lfsr & 1) ? noise_.volume : 0;
            out[3] = noise_.dac ? 2 * d - 15 : 0;
        }
        for (int i = 0; i < 4; ++i) {
            if (gains_[i] != 100) out[i] = out[i] * gains_[i] / 100;
            if (nr51_ & (0x10 << i)) left += out[i];
            if (nr51_ & (0x01 << i)) right += out[i];
        }
        left *= ((nr50_ >> 4) & 7) + 1;
        right *= (nr50_ & 7) + 1;
    }
    if (gba_) {
        left = left * psgQuarters_ / 4 + extL_;
        right = right * psgQuarters_ / 4 + extR_;
    }
    acc_[0] += static_cast<int64_t>(left) * cycles;
    acc_[1] += static_cast<int64_t>(right) * cycles;
    accCycles_ += cycles;
    sampleClock_ += cycles;
    if (sampleClock_ < cyclesPerSample_) return;
    sampleClock_ -= cyclesPerSample_;
    // The average since the last sample, then a high-pass that takes the DACs' offset off
    // the way the console's capacitor does.
    const double l = static_cast<double>(acc_[0]) / static_cast<double>(accCycles_);
    const double r = static_cast<double>(acc_[1]) / static_cast<double>(accCycles_);
    acc_[0] = acc_[1] = 0;
    accCycles_ = 0;
    dcL_ += (l - dcL_) * 0.0015;
    dcR_ += (r - dcR_) * 0.0015;
    const double gain = outGain_;
    auto clip = [gain](double v) { return static_cast<int16_t>(std::clamp(v * gain, -32767.0, 32767.0)); };
    samples_.push_back(clip(l - dcL_));
    samples_.push_back(clip(r - dcR_));
}

}  // namespace plumnin::gb
