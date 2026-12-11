#include "songs.h"

#include <algorithm>
#include <cmath>
#include <memory>

#include "vgm.h"
#include "wonderswan.h"

namespace plumws {

namespace {

// The WonderSwan as Sacar canciones runs it.
class WsMachine : public plum::SongHuntMachine, public V30MZTracer {
public:
    bool load(const std::vector<uint8_t>& rom, std::string* error) {
        if (!ws_.loadRom(rom, error)) return false;
        ws_.setSampleRate(44100);
        ws_.setDrawing(false);
        ws_.cpu().setTracer(this);
        ws_.onRam = [this](uint16_t i, uint8_t v, bool w) {
            if (events_ && i < ramSize()) events_->ram(i, v, w);
            if (w) rec_.memory(i, v, ws_.cpu().state().cycles);
        };
        ws_.onSoundWrite = [this](uint8_t port, uint8_t value, uint64_t cycles) {
            const uint8_t reg = static_cast<uint8_t>((port - 0x80) & 0x1F);
            if (events_) events_->sound(reg != 0x09);  // (channel 2's voice: a stream of samples)
            if (!rec_.recording()) return;
            rec_.port(reg, value, ws_.ram(), cycles);
            // A channel heard: on (port 0x90) with a volume (0x88-0x8B).
            if (reg == 0x10 || (reg >= 0x08 && reg <= 0x0B)) {
                const Sound::State& st = ws_.sound().state();
                for (int c = 0; c < Sound::kChannels; ++c)
                    if (((st.port[0x10] >> c) & 1) && st.port[0x08 + c]) channels_ |= 1 << c;
            }
        };
        return true;
    }

    // V30MZTracer
    void call(uint16_t cs, uint16_t ip, bool far, const uint8_t* regs) override {
        if (!events_) return;
        const uint32_t address = ((static_cast<uint32_t>(cs) << 4) + ip) & 0xFFFFF;
        events_->called(address, static_cast<uint64_t>(far) << 32 | static_cast<uint64_t>(cs) << 16 | ip, regs, 8);
    }
    void interrupt(uint8_t vector) override {
        if (events_) events_->interrupted(vector);
    }
    void returned() override {
        if (events_) events_->returned();
    }

    // SongHuntMachine
    void setEvents(plum::SongHuntEvents* events) override { events_ = events; }
    double fps() const override { return ws_.refreshRate(); }
    uint8_t* ram() override { return ws_.ram(); }
    uint32_t ramSize() const override { return ws_.color() ? 0x10000 : 0x4000; }
    // The stack: around where SS:SP was when the game was last saved.
    bool stackByte(uint32_t i) const override { return i + 0x200 >= stack_ && i < stack_ + 0x20; }
    void save(std::vector<uint8_t>* state) override {
        const V30MZ::State& st = ws_.cpu().state();
        stack_ = ((static_cast<uint32_t>(st.seg[V30MZ::SS]) << 4) + st.r[V30MZ::SP]) & 0xFFFFF;
        ws_.saveState(*state);
        state->push_back(static_cast<uint8_t>(ws_.cpu().interruptDepth()));  // (not in a savestate)
    }
    bool load(const std::vector<uint8_t>& state) override {
        if (state.empty()) return false;
        std::string why;
        if (!ws_.loadState(std::vector<uint8_t>(state.begin(), state.end() - 1), &why)) return false;
        ws_.cpu().setInterruptDepth(state.back());
        return true;
    }
    int runFrame(bool start) override {
        plum::PadState pad{};
        pad.start = start;
        ws_.setPads(pad, plum::PadState{});
        ws_.runFrame();
        int peak = 0;
        for (int16_t s : ws_.audioSamples()) peak = std::max(peak, std::abs(static_cast<int>(s)));
        ws_.clearAudio();
        return peak;
    }
    void setInterruptsOnly(bool on) override { ws_.cpu().setInterruptsOnly(on); }
    // Near or far as the game called it, returning to F000:FFF0 (far) or FFF0 in its own
    // segment (near), where it is stopped.
    void call(uint32_t, uint64_t context, const int* regs) override {
        V30MZ& cpu = ws_.cpu();
        const V30MZ::State saved = cpu.state();
        V30MZ::State& st = cpu.state();
        const bool far = (context >> 32) & 1;
        const uint16_t cs = static_cast<uint16_t>(context >> 16), ip = static_cast<uint16_t>(context);
        static constexpr int kReg[4] = {V30MZ::AX, V30MZ::BX, V30MZ::CX, V30MZ::DX};
        for (int i = 0; i < 8; ++i) {
            uint16_t& r = st.r[kReg[i & 3]];
            if (regs[i] < 0) continue;
            r = i < 4 ? static_cast<uint16_t>((r & 0xFF00) | regs[i]) : static_cast<uint16_t>((r & 0x00FF) | regs[i] << 8);
        }
        st.halted = 0;
        constexpr uint16_t kBackCs = 0xF000, kBackIp = 0xFFF0;
        if (far) {
            st.r[V30MZ::SP] = static_cast<uint16_t>(st.r[V30MZ::SP] - 2);
            cpu.write16(st.seg[V30MZ::SS], st.r[V30MZ::SP], kBackCs);
        }
        st.r[V30MZ::SP] = static_cast<uint16_t>(st.r[V30MZ::SP] - 2);
        cpu.write16(st.seg[V30MZ::SS], st.r[V30MZ::SP], kBackIp);
        st.seg[V30MZ::CS] = cs;
        st.ip = ip;
        const int depth = cpu.interruptDepth();
        int64_t cycles = 0;
        while (cycles < 6 * static_cast<int64_t>(WonderSwan::kClockHz / 75)) {
            cycles += cpu.step();
            if (st.ip == kBackIp && st.seg[V30MZ::CS] == (far ? kBackCs : cs) && cpu.interruptDepth() == depth) break;
        }
        const uint64_t now = st.cycles;
        st = saved;
        st.cycles = now;
    }
    const char* registers() const override { return "AL BL CL DL AH BH CH DH"; }
    uint64_t soundClock() const override { return ws_.cpu().state().cycles; }
    double soundClockHz() const override { return WonderSwan::kClockHz; }

    void beginRecording() override {
        rec_.begin(ws_.sound(), ws_.ram(), soundClock());
        begun_ = rec_.events().size();
        channels_ = 0;
    }
    void stopRecording() override { rec_.stop(); }
    size_t events() const override { return rec_.events().size() - begun_; }
    uint64_t eventClock(size_t i) const override { return rec_.events()[begun_ + i].clock; }
    uint32_t eventKey(size_t i) const override {
        const VgmRecorder::Event& e = rec_.events()[begun_ + i];
        return static_cast<uint32_t>(e.memory) << 24 | static_cast<uint32_t>(e.where) << 8 | e.value;
    }
    bool eventSteady(size_t i) const override {
        const VgmRecorder::Event& e = rec_.events()[begun_ + i];
        return e.memory || e.where != 0x09;
    }
    uint64_t recordingStart() const override { return rec_.startClock(); }
    int voices() const override {
        int n = 0;
        for (int c = 0; c < Sound::kChannels; ++c) n += (channels_ >> c) & 1;
        return n;
    }
    std::vector<uint8_t> finish(const std::string& title, const std::string& game, const std::string& notes, uint64_t end,
                                uint64_t loop) override {
        return rec_.finish({title, game, notes}, end, loop);
    }

private:
    mutable WonderSwan ws_;  // (its processor read from const functions)
    plum::SongHuntEvents* events_ = nullptr;
    VgmRecorder rec_;
    size_t begun_ = 0;
    int channels_ = 0;
    uint32_t stack_ = 0;
};

}  // namespace

bool SongRipper::run(const std::vector<uint8_t>& rom, const Options& options, Progress* progress, std::vector<Song>* songs,
                     std::string* error, std::string* report) {
    songs->clear();
    auto machine = std::make_unique<WsMachine>();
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

}  // namespace plumws
