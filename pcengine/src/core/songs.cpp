#include "songs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#include "core/song_hunt.h"
#include "pc_engine.h"
#include "vgm.h"

namespace plumpce {

namespace {

constexpr double kMasterHz = PcEngine::kMasterHz;

// The PC Engine as Sacar canciones runs it: the HuCard, its processor watched, its PSG
// recorded.
class PceMachine : public plum::SongHuntMachine, public HuC6280Tracer {
public:
    bool load(const std::vector<uint8_t>& rom, std::string* error) {
        if (!pce_.loadRom(rom, error)) return false;
        pce_.setSampleRate(44100);
        pce_.setDrawing(false);
        pce_.cpu().setTracer(this);
        pce_.onRam = [this](uint16_t i, uint8_t v, bool w) {
            if (events_) events_->ram(i, v, w);
        };
        pce_.onPsgWrite = [this](uint8_t reg, uint8_t value, uint64_t clock) {
            // (A stream of samples: register 6 written again and again, DDA, with the
            // channel chosen by register 0.)
            if (events_) events_->sound(reg != 0 && reg != 6);
            if (!recording_) return;
            rec_.write(reg, value, clock);
            if (reg == 0) select_ = value & 7;
            if (reg == 4 && (value & 0x80) && (value & 0x1F) && select_ < 6) channels_ |= 1 << select_;
        };
        return true;
    }

    // HuC6280Tracer
    void call(uint16_t to, uint8_t a, uint8_t x, uint8_t y) override {
        if (!events_) return;
        uint64_t mpr = 0;
        for (int i = 0; i < 8; ++i) mpr |= static_cast<uint64_t>(pce_.cpu().state().mpr[i]) << (8 * i);
        const uint8_t regs[3] = {a, x, y};
        events_->called(pce_.cpu().physical(to), mpr, regs, 3);
    }
    void interrupt(uint16_t vector) override {
        if (events_) events_->interrupted(vector);
    }
    void returned() override {
        if (events_) events_->returned();
    }

    // SongHuntMachine
    void setEvents(plum::SongHuntEvents* events) override { events_ = events; }
    double fps() const override { return pce_.refreshRate(); }
    uint8_t* ram() override { return pce_.ram(); }
    uint32_t ramSize() const override { return PcEngine::kRamSize; }
    bool stackByte(uint32_t i) const override { return i >= 0x100 && i < 0x200; }
    void save(std::vector<uint8_t>* state) override {
        pce_.saveState(*state);
        state->push_back(static_cast<uint8_t>(pce_.cpu().interruptDepth()));  // (not in a savestate)
    }
    bool load(const std::vector<uint8_t>& state) override {
        if (state.empty()) return false;
        std::string why;
        if (!pce_.loadState(std::vector<uint8_t>(state.begin(), state.end() - 1), &why)) return false;
        pce_.cpu().setInterruptDepth(state.back());
        pce_.setPads(plum::PadState{}, plum::PadState{});
        return true;
    }
    int runFrame(bool start) override {
        plum::PadState pad{};
        pad.start = start;
        pce_.setPads(pad, plum::PadState{});
        pce_.runFrame();
        int peak = 0;
        for (int16_t s : pce_.audioSamples()) peak = std::max(peak, std::abs(static_cast<int>(s)));
        pce_.clearAudio();
        return peak;
    }
    void setInterruptsOnly(bool on) override { pce_.cpu().setInterruptsOnly(on); }
    // With the banks it had, from the bank its address is in, back to 0000 when it returns.
    void call(uint32_t address, uint64_t context, const int* regs) override {
        HuC6280& cpu = pce_.cpu();
        const HuC6280::State saved = cpu.state();
        HuC6280::State& st = cpu.state();
        int slot = 7;
        for (int i = 0; i < 8; ++i) {
            st.mpr[i] = static_cast<uint8_t>(context >> (8 * i));
            if (st.mpr[i] == address >> 13 && slot == 7) slot = i;
        }
        uint8_t* r[3] = {&st.a, &st.x, &st.y};
        for (int i = 0; i < 3; ++i)
            if (regs[i] >= 0) *r[i] = static_cast<uint8_t>(regs[i]);
        const uint8_t s0 = st.s;
        const int depth = cpu.interruptDepth();
        cpu.write(static_cast<uint16_t>(0x2100 | st.s--), 0xFF);
        cpu.write(static_cast<uint16_t>(0x2100 | st.s--), 0xFF);
        st.pc = static_cast<uint16_t>(slot << 13 | (address & 0x1FFF));
        int64_t clocks = 0;
        while (clocks < 6 * static_cast<int64_t>(kMasterHz / 60)) {
            clocks += cpu.step();
            if (st.pc == 0x0000 && st.s == s0 && cpu.interruptDepth() == depth) break;
        }
        const uint64_t clock = st.clock;
        const int fast = st.fast;
        st = saved;
        st.clock = clock;
        st.fast = static_cast<uint8_t>(fast);
    }
    const char* registers() const override { return "A X Y"; }
    uint64_t soundClock() const override { return pce_.soundClock(); }
    double soundClockHz() const override { return kMasterHz; }

    void beginRecording() override {
        rec_.begin(pce_.psg(), pce_.soundClock());
        begun_ = rec_.events().size();
        recording_ = true;
        channels_ = 0;
        select_ = pce_.psg().state().select;
    }
    void stopRecording() override { recording_ = false; }
    size_t events() const override { return rec_.events().size() - begun_; }
    uint64_t eventClock(size_t i) const override { return rec_.events()[begun_ + i].clock; }
    uint32_t eventKey(size_t i) const override {
        const VgmRecorder::Event& e = rec_.events()[begun_ + i];
        return static_cast<uint32_t>(e.reg) << 8 | e.value;
    }
    bool eventSteady(size_t i) const override {
        const uint8_t reg = rec_.events()[begun_ + i].reg;
        return reg != 0 && reg != 6;
    }
    uint64_t recordingStart() const override { return rec_.startClock(); }
    int voices() const override {
        int n = 0;
        for (int c = 0; c < Psg::kChannels; ++c) n += (channels_ >> c) & 1;
        return n;
    }
    std::vector<uint8_t> finish(const std::string& title, const std::string& game, const std::string& notes, uint64_t end,
                                uint64_t loop) override {
        return rec_.finish({title, game, notes}, end, loop);
    }

private:
    PcEngine pce_;
    plum::SongHuntEvents* events_ = nullptr;
    VgmRecorder rec_;
    size_t begun_ = 0;
    bool recording_ = false;
    int channels_ = 0, select_ = 0;
};

}  // namespace

bool SongRipper::run(const std::vector<uint8_t>& rom, const Options& options, Progress* progress, std::vector<Song>* songs,
                     std::string* error, std::string* report) {
    songs->clear();
    auto machine = std::make_unique<PceMachine>();
    if (!machine->load(rom, error)) return false;
    return plum::SongHunt::run(*machine, options, progress, songs, error, report);
}

std::vector<int16_t> SongRipper::render(const Song& song, int rate, double fadeSeconds) {
    const bool loops = song.loopSeconds > 0;
    const double seconds = loops ? song.seconds + song.loopSeconds + fadeSeconds : song.seconds;
    std::vector<int16_t> pcm;
    std::string error;
    if (!renderVgm(song.vgz, seconds, rate, &pcm, &error)) return {};
    if (loops) plum::SongHunt::fadeOut(&pcm, rate, fadeSeconds);
    return pcm;
}

}  // namespace plumpce
