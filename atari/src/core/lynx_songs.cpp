#include "lynx_songs.h"

#include <algorithm>
#include <memory>

#include "lynx.h"
#include "lynx_vgm.h"

namespace plumatari {

namespace {

// The Lynx as Sacar canciones runs it: the cartridge, its processor watched, Mikey's sound
// recorded.
class LynxMachine : public plum::SongHuntMachine, public C65SC02Tracer {
public:
    bool load(const std::vector<uint8_t>& rom, const std::vector<uint8_t>& bios, std::string* error) {
        if (!bios.empty()) lynx_.setBios(bios);
        if (!lynx_.loadRom(rom, error)) return false;
        lynx_.setSampleRate(44100);
        lynx_.setDrawing(false);
        lynx_.reset();
        lynx_.cpu().setTracer(this);
        lynx_.onRam = [this](uint16_t a, uint8_t v, bool w) {
            if (events_) events_->ram(a, v, w);
        };
        lynx_.onSoundWrite = [this](uint8_t reg, uint8_t value, uint64_t ticks) {
            if (events_) events_->sound(true);  // (the Lynx has no stream of samples of its own)
            if (!rec_.recording()) return;
            rec_.write(reg, value, ticks);
            // A channel heard: a volume and its counter on.
            if (reg >= 0x20 && reg < 0x40 && ((reg & 7) == 0 || (reg & 7) == 5)) {
                const int ch = (reg - 0x20) >> 3;
                const uint8_t base = static_cast<uint8_t>(0x20 + 8 * ch);
                if (lynx_.soundRegister(base) && (lynx_.soundRegister(static_cast<uint8_t>(base + 5)) & 0x08)) channels_ |= 1 << ch;
            }
        };
        return true;
    }

    // C65SC02Tracer
    void call(uint16_t to, uint8_t a, uint8_t x, uint8_t y) override {
        if (!events_) return;
        const uint8_t regs[3] = {a, x, y};
        events_->called(to, 0, regs, 3);
    }
    void interrupt(uint16_t vector) override {
        if (events_) events_->interrupted(vector);
    }
    void returned() override {
        if (events_) events_->returned();
    }

    // SongHuntMachine
    void setEvents(plum::SongHuntEvents* events) override { events_ = events; }
    double fps() const override { return lynx_.refreshRate(); }
    uint8_t* ram() override { return lynx_.ram(); }
    uint32_t ramSize() const override { return 0x10000; }
    bool stackByte(uint32_t i) const override { return i >= 0x100 && i < 0x200; }
    void save(std::vector<uint8_t>* state) override {
        lynx_.saveState(*state);
        state->push_back(static_cast<uint8_t>(lynx_.cpu().interruptDepth()));  // (not in a savestate)
    }
    bool load(const std::vector<uint8_t>& state) override {
        if (state.empty()) return false;
        std::string why;
        if (!lynx_.loadState(std::vector<uint8_t>(state.begin(), state.end() - 1), &why)) return false;
        lynx_.cpu().setInterruptDepth(state.back());
        lynx_.setPads(plum::PadState{}, plum::PadState{});
        return true;
    }
    int runFrame(bool start) override {
        plum::PadState pad{};
        pad.a = start;  // (Pause, the Lynx's start, would stop the game)
        lynx_.setPads(pad, plum::PadState{});
        lynx_.runFrame();
        // How far it swings, not how far from 0: a channel left still keeps its output.
        int low = 0, high = 0;
        if (!lynx_.audioSamples().empty()) low = high = lynx_.audioSamples().front();
        for (int16_t s : lynx_.audioSamples()) {
            low = std::min(low, static_cast<int>(s));
            high = std::max(high, static_cast<int>(s));
        }
        lynx_.clearAudio();
        return (high - low) / 2;
    }
    void setInterruptsOnly(bool on) override { lynx_.cpu().setInterruptsOnly(on); }
    // The routine at its address (the Lynx's RAM is all one), returning to 0000.
    void call(uint32_t address, uint64_t, const int* regs) override {
        C65SC02& cpu = lynx_.cpu();
        const C65SC02::State saved = cpu.state();
        C65SC02::State& st = cpu.state();
        uint8_t* r[3] = {&st.a, &st.x, &st.y};
        for (int i = 0; i < 3; ++i)
            if (regs[i] >= 0) *r[i] = static_cast<uint8_t>(regs[i]);
        const uint8_t s0 = st.sp;
        const int depth = cpu.interruptDepth();
        lynx_.busWrite(static_cast<uint16_t>(0x100 | st.sp--), 0xFF);
        lynx_.busWrite(static_cast<uint16_t>(0x100 | st.sp--), 0xFF);
        st.pc = static_cast<uint16_t>(address);
        for (int64_t cycles = 0; cycles < 6 * 16000000 / 4 / 75;) {
            cycles += cpu.step();
            if (st.pc == 0x0000 && st.sp == s0 && cpu.interruptDepth() == depth) break;
        }
        st = saved;
    }
    const char* registers() const override { return "A X Y"; }
    uint64_t soundClock() const override { return lynx_.ticks(); }
    double soundClockHz() const override { return Lynx::kClockHz; }

    void beginRecording() override {
        rec_.begin(lynx_, lynx_.ticks());
        begun_ = rec_.events().size();
        channels_ = 0;
    }
    void stopRecording() override { rec_.stop(); }
    size_t events() const override { return rec_.events().size() - begun_; }
    uint64_t eventClock(size_t i) const override { return rec_.events()[begun_ + i].clock; }
    uint32_t eventKey(size_t i) const override {
        const LynxVgmRecorder::Event& e = rec_.events()[begun_ + i];
        return static_cast<uint32_t>(e.reg) << 8 | e.value;
    }
    bool eventSteady(size_t) const override { return true; }
    uint64_t recordingStart() const override { return rec_.startClock(); }
    int voices() const override {
        int n = 0;
        for (int c = 0; c < 4; ++c) n += (channels_ >> c) & 1;
        return n;
    }
    std::vector<uint8_t> finish(const std::string& title, const std::string& game, const std::string& notes, uint64_t end,
                                uint64_t loop) override {
        return rec_.finish({title, game, notes}, end, loop);
    }

private:
    mutable Lynx lynx_;  // (its refresh rate and RAM read from const functions)
    plum::SongHuntEvents* events_ = nullptr;
    LynxVgmRecorder rec_;
    size_t begun_ = 0;
    int channels_ = 0;
};

}  // namespace

bool LynxSongRipper::run(const std::vector<uint8_t>& rom, const std::vector<uint8_t>& bios, const Options& options,
                         Progress* progress, std::vector<Song>* songs, std::string* error, std::string* report) {
    songs->clear();
    auto machine = std::make_unique<LynxMachine>();
    if (!machine->load(rom, bios, error)) return false;
    return plum::SongHunt::run(*machine, options, progress, songs, error, report);
}

std::vector<int16_t> LynxSongRipper::render(const Song& song, int rate, double fadeSeconds) {
    const bool loops = song.loopSeconds > 0;
    const double seconds = loops ? song.seconds + song.loopSeconds + fadeSeconds : song.seconds;
    std::vector<int16_t> pcm;
    std::string error;
    if (!renderLynxVgm(song.vgz, seconds, rate, &pcm, &error)) return {};
    if (loops) plum::SongHunt::fadeOut(&pcm, rate, fadeSeconds);
    return pcm;
}

}  // namespace plumatari
