#pragma once

#include <cstdint>
#include <vector>

#include "core/state_io.h"
#include "../synth_music.h"

namespace plumnin::gb {

// The sound chip: two square waves (the first with a sweep), a wave of 32 samples
// and noise, mixed to stereo.
class Apu {
public:
    void reset(bool color);
    // `cycles` of the 4194304 Hz clock (2 per M-cycle in double speed, 4 otherwise).
    void run(int cycles);
    // A falling edge of the divider's bit 12 (13 in double speed): the frame sequencer.
    void frameSequencerClock();
    void setDivHigh(bool high) { divHigh_ = high; }  // the counter bit, read when switched on
    void frameSequencerSecondary();  // the rising edge of the counter bit, half a step later
    uint8_t read(uint16_t address) const;
    void write(uint16_t address, uint8_t value);

    // The Color's PCM12 and PCM34 (FF76, FF77): what the first two channels (`pair` 0) or
    // the last two (1) put out now, 0-15 each, the higher channel in the high nibble.
    uint8_t pcm(int pair) const;

    // The registers FF10-FF3F as last written, the wave RAM included, for a recording.
    void registers(uint8_t out[0x30]) const;

    void setSampleRate(double hz) { cyclesPerSample_ = 4194304.0 / hz; }
    // Moves what was made since the last call to `out`, interleaved stereo.
    void takeSamples(std::vector<int16_t>& out) {
        out.insert(out.end(), samples_.begin(), samples_.end());
        samples_.clear();
    }

    // What channel `ch` (0-3: the squares, the wave, the noise) is playing, for the
    // synthesizer.
    void musicVoice(int ch, SynthMusic::VoiceState& out) const;
    // Every fingerprint the noise channel can have (its NR43 and its envelope), and the first
    // channel's when it sweeps: what sound effects are made of, and songs hardly ever.
    static std::vector<uint32_t> effectFingerprints();
    // The channels (a bit each) heard at full volume; the rest at `percent`.
    void setChannelGains(uint32_t full, uint32_t silent, int percent) {
        for (int i = 0; i < 4; ++i) gains_[i] = (silent >> i) & 1 ? 0 : (full >> i) & 1 ? 100 : percent;
    }

    // The Game Boy Advance's version of the chip: a wave RAM of two banks of 32 samples
    // (one played, the other one written), the wave's 75% volume, the four channels' share
    // of the mix (SOUNDCNT_H: 25, 50 or 100%) and the console's two channels of samples
    // added to them (`left`, `right`: their sum, in the chip's units). Its 16.78 MHz clock
    // is divided by four as it reaches run().
    void resetGba();
    void setGbaMix(int psgQuarters, int left, int right) {
        psgQuarters_ = psgQuarters;
        extL_ = left;
        extR_ = right;
    }
    template <class Ar>
    void gbaState(Ar& ar) {
        ar(gbaWave_, waveBank_, waveDouble_, wave75_, psgQuarters_, extL_, extR_);
    }

    template <class Ar>
    void state(Ar& ar) {
        for (auto& s : sq_)
            ar(s.on, s.dac, s.length, s.lengthOn, s.duty, s.step, s.timer, s.freq, s.volume, s.envInit, s.envUp,
               s.envPeriod, s.envTimer, s.sweepPeriod, s.sweepDown, s.sweepShift, s.sweepTimer, s.sweepOn, s.shadow,
               s.negUsed, s.nrx2);
        ar(wave_.on, wave_.dac, wave_.length, wave_.lengthOn, wave_.timer, wave_.freq, wave_.pos, wave_.level,
           wave_.sample, wave_.loaded, waveRam_);
        ar(noise_.on, noise_.dac, noise_.length, noise_.lengthOn, noise_.timer, noise_.lfsr, noise_.nr43,
           noise_.volume, noise_.envInit, noise_.envUp, noise_.envPeriod, noise_.envTimer, noise_.nr42);
        ar(power_, nr50_, nr51_, seqStep_, regs_, acc_, accCycles_, sampleClock_, dcL_, dcR_);
    }

    // What the trigger timing adds, saved apart so that older states still load.
    template <class Ar>
    void timingState(Ar& ar) {
        ar(clocks_, lastRun_, sq_[0].quiet, sq_[1].quiet);
    }
    template <class Ar>
    void envelopeState(Ar& ar) {
        for (Envelope* e : {&sq_[0].env, &sq_[1].env, &noise_.env}) ar(e->countdown, e->clock, e->locked, e->shouldLock);
    }
    template <class Ar>
    void sweepState(Ar& ar) {
        ar(sweep_.shadow, sweep_.addend, sweep_.completed, sweep_.calc, sweep_.reload, sweep_.counter, sweep_.hold,
           sweep_.unshifted, sweep_.instant);
    }
    template <class Ar>
    void skipState(Ar& ar) {
        ar(skipStep_);
    }
    template <class Ar>
    void noiseState(Ar& ar) {
        ar(alignment_, noise_.counter, noise_.countdown, noise_.counting, noise_.background, noise_.startedDacOff,
           noise_.didStep);
    }

private:
    uint32_t clocks_ = 0;  // 4 MHz clocks run, for the 1 MHz phase
    int lastRun_ = 4;      // clocks in the last M-cycle: 2 at double speed
    // The envelope as SameBoy models it: a 3-bit countdown that steps on the frame
    // sequencer's step 7, a clock raised half a step after it reaches 0 and the volume
    // change on the step after that, a lock once the volume is at its end.
    struct Envelope {
        uint8_t countdown = 0;
        bool clock = false, locked = false, shouldLock = false;
    };
    struct Square {
        bool on = false, dac = false;
        int length = 0;
        bool lengthOn = false;
        uint8_t duty = 0, step = 0;
        int timer = 0;
        uint16_t freq = 0;
        uint8_t volume = 0, envInit = 0;
        bool envUp = false;
        uint8_t envPeriod = 0, envTimer = 0;
        uint8_t sweepPeriod = 0;
        bool sweepDown = false;
        uint8_t sweepShift = 0, sweepTimer = 0;
        bool sweepOn = false;
        uint16_t shadow = 0;
        bool negUsed = false;
        uint8_t nrx2 = 0;
        bool quiet = false;
        Envelope env;
    };
    struct Wave {
        bool on = false, dac = false;
        int length = 0;
        bool lengthOn = false;
        int timer = 0;
        uint16_t freq = 0;
        uint8_t pos = 0, level = 0, sample = 0;
        int loaded = 0;  // the period the timer was last reloaded with (0: not since the trigger)
    };
    struct Noise {
        bool on = false, dac = false;
        int length = 0;
        bool lengthOn = false;
        int timer = 0;
        uint16_t lfsr = 0x7FFF;
        uint8_t nr43 = 0;
        uint8_t volume = 0, envInit = 0;
        bool envUp = false;
        uint8_t envPeriod = 0, envTimer = 0;
        uint8_t nr42 = 0;
        Envelope env;
        uint16_t counter = 0;  // the divider's 14-bit counter, clocking the LFSR
        int countdown = 0;     // 2 MHz ticks to its next count
        bool counting = false, background = false, startedDacOff = false, didStep = false;
    };
    uint32_t alignment_ = 0;  // 2 MHz ticks run
    bool divHigh_ = false;
    uint8_t skipStep_ = 0;
    void noiseTrigger();
    static void envelopeTick(Envelope& e, uint8_t& volume, uint8_t nrx2);
    static void envelopeWrite(Envelope& e, uint8_t& volume, uint8_t value, uint8_t old);
    void noiseTicks(int ticks);

    // The first channel's sweep as SameBoy models it: the next frequency is worked out
    // ahead (shadow + addend) and set on the sweep step; the overflow check comes when a
    // shifter has run for `shift` 1 MHz ticks after it.
    struct Sweep {
        uint16_t shadow = 0, addend = 0, completed = 0;
        int calc = 0, reload = 0, hold = 0;  // 1 MHz ticks, 1 MHz ticks, 2 MHz ticks
        uint8_t counter = 0;
        bool unshifted = false, instant = false;
    } sweep_;
    void sweepStep();
    void sweepDone();
    void sweepTicks(int ticks);
    bool waveJustRead() const;
    void trigger(int ch);
    void lengthWrite(bool& lengthOn, int& length, bool& on, uint8_t value, int max);
    void mix(int cycles);

    Square sq_[2];
    Wave wave_;
    Noise noise_;
    uint8_t waveRam_[16] = {};
    uint8_t regs_[0x30] = {};  // what was written, FF10-FF3F, for the reads
    bool power_ = true, color_ = false;
    uint8_t nr50_ = 0, nr51_ = 0;
    uint8_t seqStep_ = 0;

    double cyclesPerSample_ = 4194304.0 / 44100.0;
    double sampleClock_ = 0;
    int64_t acc_[2] = {};
    int64_t accCycles_ = 0;
    double dcL_ = 0, dcR_ = 0;
    std::vector<int16_t> samples_;
    uint32_t triggers_[4] = {};  // key ons, for the synthesizer
    int gains_[4] = {100, 100, 100, 100};
    // The Game Boy Advance's (resetGba).
    bool gba_ = false;
    uint8_t gbaWave_[32] = {};
    uint8_t waveBank_ = 0;
    bool waveDouble_ = false, wave75_ = false;
    int psgQuarters_ = 4, extL_ = 0, extR_ = 0;
    double outGain_ = 60.0;
};

}  // namespace plumnin::gb
