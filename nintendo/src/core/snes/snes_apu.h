#pragma once

#include <array>
#include <functional>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "core/state_io.h"
#include "../synth_music.h"
#include "snes_smp.h"

namespace plumnin::snes {

// The S-DSP: eight voices that play BRR samples from the sound module's RAM, with
// their Gaussian interpolation, ADSR and GAIN envelopes, noise and pitch modulation,
// and the echo with its eight-tap filter. One stereo sample every 32 cycles of the
// SPC700, 32 000 a second, made a step at a time on each of those cycles as the chip
// does: each voice reads its registers and the RAM, and writes ENDX, ENVX and OUTX, on
// its own cycles of the 32, so the sound program sees them change when the chip would.
class Dsp {
public:
    explicit Dsp(std::array<uint8_t, 0x10000>& ram);
    void power();
    uint8_t read(uint8_t address) const { return regs_[address & 0x7F]; }
    void write(uint8_t address, uint8_t value);
    // How many times voice `i` has been keyed on so far.
    uint32_t keyOns(int i) const { return kons_[static_cast<size_t>(i & 7)]; }
    // One cycle of the 32 of a sample; the one that ends it adds the sample to `out` as
    // left and right.
    void step(std::vector<int16_t>& out);
    // Where in the 32 it is (for a state from before it went a cycle at a time).
    void setPhase(int phase) { phase_ = static_cast<uint8_t>(phase & 31); }
    // The 32 cycles of a sample.
    void sample(std::vector<int16_t>& out) {
        for (int i = 0; i < 32; ++i) step(out);
    }

    // What voice `i` is playing, for the synthesizer: its sample (by a fingerprint of
    // its BRR data, with the note it was recorded at worked out once), its pitch, its
    // volume and its key ons. A voice playing the noise is Kind::Noise.
    void musicVoice(int i, SynthMusic::VoiceState& out);
    // The voices (a bit each) heard at full volume; the rest at `percent`.
    void setVoiceGains(uint32_t full, uint32_t silent, int percent) {
        for (int i = 0; i < 8; ++i)
            gains_[static_cast<size_t>(i)] = (silent >> i) & 1 ? 0 : (full >> i) & 1 ? 100 : percent;
    }
    // A sample in the sound RAM, decoded from its BRR blocks (up to 2 seconds): where it
    // loops back to and whether it does. Public for the tests.
    static std::vector<int16_t> decodeSample(const std::array<uint8_t, 0x10000>& ram, uint16_t start, uint16_t loop,
                                             size_t* loopIndex, bool* looped);

    template <class Ar>
    void state(Ar& ar) {
        ar(regs_, phase_, counter_, noise_, everyOther_, newKon_, kon_, koff_, echoOffset_, echoLength_, esa_, echoPos_);
        ar(endxBuf_, envxBuf_, outxBuf_, pmon_, non_, eon_, dir_, dirAddr_, srcn_, adsr1_, brrHeader_, brrByte_,
           brrNextAddr_, pitch_, output_, looped_, echoPtr_, echoEnabled_);
        ar(mainOut_, echoOut_, echoIn_);
        for (auto& h : echoHistory_) ar(h);
        for (Voice& v : voices_) {
            ar(v.buffer, v.bufferPos, v.interpPos, v.brrAddr, v.brrOffset, v.konDelay, v.envMode, v.env, v.hiddenEnv,
               v.envxOut);
        }
        // What the synthesizer was told of each voice's sample is the RAM's as it was: after
        // a state is loaded, looked at again in the new one.
        voiceSample_.fill(nullptr);
    }
    // A state saved before the DSP went a cycle at a time: its registers and voices, the
    // rest from the start of a sample.
    template <class Ar>
    void oldState(Ar& ar) {
        ar(regs_, counter_, noise_, everyOther_, newKon_, kon_, koff_, echoOffset_, echoLength_, esa_, echoPos_);
        std::array<std::array<int32_t, 2>, 8> history{};
        for (auto& h : history) ar(h);
        for (int i = 0; i < 8; ++i) echoHistory_[i] = echoHistory_[i + 8] = history[static_cast<size_t>(i)];
        for (Voice& v : voices_) ar(v.buffer, v.bufferPos, v.interpPos, v.brrAddr, v.brrOffset, v.konDelay, v.envMode, v.env, v.hiddenEnv);
        voiceSample_.fill(nullptr);
    }

private:
    enum EnvMode : uint8_t { Release, Attack, Decay, Sustain };
    struct Voice {
        std::array<int16_t, 12> buffer{};
        uint8_t bufferPos = 0;
        int32_t interpPos = 0;
        uint16_t brrAddr = 0;
        uint8_t brrOffset = 1;
        uint8_t konDelay = 0;
        uint8_t envMode = Release;
        int32_t env = 0, hiddenEnv = 0;
        uint8_t envxOut = 0;
    };

    bool counterFires(int rate) const;
    void runEnvelope(Voice& v, int index);
    void decodeBrr(Voice& v);
    int interpolate(const Voice& v) const;
    uint8_t& reg(int voice, int r) { return regs_[static_cast<size_t>(voice * 0x10 + r)]; }

    // The voices' steps (V1 to V9, in the order of the chip's cycles) and the echo's.
    void voiceOutput(int i, int ch);
    void v1(int i);
    void v2(int i);
    void v3a(int i);
    void v3b(int i);
    void v3c(int i);
    void v3(int i) { v3a(i), v3b(i), v3c(i); }
    void v4(int i);
    void v5(int i);
    void v6(int i);
    void v7(int i);
    void v8(int i);
    void v9(int i);
    int fir(int tap, int ch) const;
    void echoRead(int ch);
    int echoOutput(int ch) const;
    void echoWrite(int ch);

    std::array<uint8_t, 0x10000>& ram_;
    std::array<uint8_t, 128> regs_{};
    std::array<Voice, 8> voices_{};
    uint8_t phase_ = 0;
    int32_t counter_ = 0;
    int32_t noise_ = 0x4000;
    bool everyOther_ = true;
    uint8_t newKon_ = 0, kon_ = 0, koff_ = 0;
    uint16_t echoOffset_ = 0, echoLength_ = 0;
    uint8_t esa_ = 0;
    uint8_t echoPos_ = 0;
    std::array<std::array<int32_t, 2>, 16> echoHistory_{};  // the eight twice, for the taps to run on
    // What the steps hand each other, as the chip's latches do.
    uint8_t endxBuf_ = 0, envxBuf_ = 0, outxBuf_ = 0;
    uint8_t pmon_ = 0, non_ = 0, eon_ = 0, dir_ = 0;
    uint16_t dirAddr_ = 0;
    uint8_t srcn_ = 0, adsr1_ = 0, brrHeader_ = 0, brrByte_ = 0;
    uint16_t brrNextAddr_ = 0;
    int32_t pitch_ = 0, output_ = 0;
    uint8_t looped_ = 0;
    uint16_t echoPtr_ = 0;
    uint8_t echoEnabled_ = 0;
    std::array<int32_t, 2> mainOut_{}, echoOut_{}, echoIn_{};

    // For the synthesizer, not part of the state.
    struct MusicSample {
        uint32_t fingerprint = 0;
        double hz = 0;  // its note at 32 kHz, 0 for none
        SynthMusic::Traits traits;
    };
    std::map<uint64_t, MusicSample> musicSamples_;  // by start, loop and a hash of its data
    std::array<const MusicSample*, 8> voiceSample_{};
    std::array<uint32_t, 8> kons_{}, sampledAt_{};
    std::array<uint16_t, 8> voiceSource_{};
    std::array<int, 8> gains_{100, 100, 100, 100, 100, 100, 100, 100};
};

// The sound module: the SPC700 with its 64 KB of RAM, the IPL ROM that loads the
// game's program, its three timers, the four ports it talks to the main processor
// through, and the DSP. It runs behind the main processor and catches up whenever
// the main processor reads or writes a port.
class Apu : private SmpBus {
public:
    Apu();
    void power();
    void reset();
    // The master clock's rate (NTSC or PAL), to convert its time into the SPC700's.
    void setMasterRate(double hz) { masterHz_ = static_cast<int64_t>(hz); }
    // Time passed on the main processor's side, in master clocks.
    void addTime(uint32_t clocks) { budget_ += static_cast<int64_t>(clocks) * kSmpHz; }
    void catchUp();

    uint8_t readPort(int port) {
        catchUp();
        return out_[static_cast<size_t>(port & 3)];
    }
    void writePort(int port, uint8_t value) {
        catchUp();
        in_[static_cast<size_t>(port & 3)] = value;
        if (portWatch) portWatch(port & 3, value);
    }
    // Told of every write of the main processor to a port (Sacar canciones watches how
    // the game asks the sound driver for its songs).
    std::function<void(int port, uint8_t value)> portWatch;
    // The SPC700's clock so far (1.024 MHz), and the DSP.
    uint64_t smpClock() const { return dspSamples_ * 32 + dspClock_; }
    const Dsp& dsp() const { return dsp_; }
    Dsp& dsp() { return dsp_; }
    // The sound made, at the frontend's rate.
    void setSampleRate(double hz) { outRate_ = hz; }
    void takeSamples(std::vector<int16_t>& out);

    // The synthesizer (not owned, null for none): polled 500 times a second, its clock
    // the DSP's samples.
    void setSynth(SynthMusic* synth) { synth_ = synth; }
    uint64_t musicClock() const { return dspSamples_; }
    void setVoiceGains(uint32_t full, uint32_t silent, int percent) { dsp_.setVoiceGains(full, silent, percent); }

    std::array<uint8_t, 0x10000>& ram() { return ram_; }

    // The sound as an SPC file (the usual one for a SNES song: the sound processor's
    // registers, its RAM and the DSP's, from which a player goes on with the music), with
    // its title and game in the ID666 tag, and `seconds` its length to play before it
    // fades (0: none given).
    std::vector<uint8_t> saveSpc(const std::string& title, const std::string& game, int seconds) const;
    // Goes on from an SPC file. False if it is not one.
    bool loadSpc(const std::vector<uint8_t>& spc);
    static bool isSpc(const std::vector<uint8_t>& data);

    template <class Ar>
    void state(Ar& ar) {
        smp_.state(ar);
        dsp_.state(ar);
        ar(ram_, in_, out_, control_, dspAddr_, test_, budget_, dspClock_, resamplePos_, lastL_, lastR_, aux_);
        for (Timer& t : timers_) ar(t.target, t.stage, t.counter, t.output, t.enabled);
    }
    // A state saved before the DSP went a cycle at a time (block SNAP, "plumnin APU 1").
    template <class Ar>
    void oldState(Ar& ar) {
        smp_.state(ar);
        dsp_.oldState(ar);
        ar(ram_, in_, out_, control_, dspAddr_, test_, budget_, dspClock_, resamplePos_, lastL_, lastR_);
        for (Timer& t : timers_) ar(t.target, t.stage, t.counter, t.output, t.enabled);
        // The old DSP made a sample when this clock came to 32; the new one is on step 0 then.
        dsp_.setPhase(dspClock_);
        aux_ = {ram_[0xF8], ram_[0xF9]};
    }

private:
    static constexpr int64_t kSmpHz = 1024000;
    struct Timer {
        uint8_t target = 0;
        uint8_t stage = 0;
        uint8_t counter = 0;
        uint8_t output = 0;
        bool enabled = false;
    };

    uint8_t read(uint16_t address) override;
    void write(uint16_t address, uint8_t value) override;
    void idle() override { cycle(); }
    void cycle();

    Smp smp_;
    std::array<uint8_t, 0x10000> ram_{};
    Dsp dsp_;
    std::array<uint8_t, 4> in_{}, out_{};
    std::array<uint8_t, 2> aux_{};  // F8 and F9
    uint8_t control_ = 0x80, dspAddr_ = 0, test_ = 0x0A;
    std::array<Timer, 3> timers_{};
    int64_t masterHz_ = 21477272;
    int64_t budget_ = 0;
    uint8_t dspClock_ = 0;

    SynthMusic* synth_ = nullptr;
    uint64_t dspSamples_ = 0;
    std::vector<int16_t> samples_;  // at 32 kHz
    double outRate_ = 44100, resamplePos_ = 0;
    int16_t lastL_ = 0, lastR_ = 0;
};

}  // namespace plumnin::snes
