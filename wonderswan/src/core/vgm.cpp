#include "vgm.h"

#include <algorithm>

#include "core/vgm_format.h"
#include "sound.h"

namespace plumws {

namespace {

constexpr double kClockHz = Sound::kClockHz;
constexpr uint32_t kHeaderClock = 0xC0;
constexpr int kWaveBytes = 64;

}  // namespace

void VgmRecorder::waves(const uint8_t* ram, uint64_t clock) {
    for (int i = 0; i < kWaveBytes; ++i)
        events_.push_back({clock, true, static_cast<uint16_t>(waveBase_ + i), ram[(waveBase_ + i) & 0xFFFF]});
}

void VgmRecorder::begin(const Sound& sound, const uint8_t* ram, uint64_t clock) {
    events_.clear();
    start_ = clock;
    recording_ = true;
    const Sound::State& st = sound.state();
    waveBase_ = static_cast<uint16_t>(st.port[0x0F] << 6);
    waves(ram, clock);
    for (int p = 0; p < 0x15; ++p)
        if (p != 0x12 && p != 0x13) events_.push_back({clock, false, static_cast<uint16_t>(p), st.port[p]});
}

void VgmRecorder::port(uint8_t reg, uint8_t value, const uint8_t* ram, uint64_t clock) {
    if (!recording_) return;
    clock = std::max(clock, start_);
    events_.push_back({clock, false, reg, value});
    if (reg == 0x0F && static_cast<uint16_t>(value << 6) != waveBase_) {
        waveBase_ = static_cast<uint16_t>(value << 6);
        waves(ram, clock);
    }
}

void VgmRecorder::memory(uint16_t offset, uint8_t value, uint64_t clock) {
    if (!recording_ || offset < waveBase_ || offset >= waveBase_ + kWaveBytes) return;
    events_.push_back({std::max(clock, start_), true, offset, value});
}

std::vector<uint8_t> VgmRecorder::finish(const Tag& tag, uint64_t end, uint64_t loop) const {
    auto ticks = [this](uint64_t clock) {
        return static_cast<uint64_t>(static_cast<double>(clock - std::min(clock, start_)) * plum::vgm::kTickRate / kClockHz + 0.5);
    };
    std::vector<uint8_t> file(0x100, 0);
    std::copy_n("Vgm ", 4, file.begin());
    plum::vgm::put32(file, 0x08, 0x171);
    plum::vgm::put32(file, 0x34, 0x100 - 0x34);
    plum::vgm::put32(file, kHeaderClock, static_cast<uint32_t>(kClockHz));
    uint64_t samples = 0, loopAt = 0;
    size_t loopOffset = 0;
    const uint64_t endTicks = ticks(end);
    auto markLoop = [&] {
        loopAt = std::min(ticks(loop), endTicks);
        plum::vgm::appendWait(file, &samples, loopAt, true);
        loopOffset = file.size();
    };
    for (const Event& e : events_) {
        if (e.clock >= end) break;
        if (loop && !loopOffset && e.clock >= loop) markLoop();
        plum::vgm::appendWait(file, &samples, ticks(e.clock), true);
        if (e.memory) file.insert(file.end(), {0xC6, static_cast<uint8_t>(e.where >> 8), static_cast<uint8_t>(e.where), e.value});
        else file.insert(file.end(), {0xBC, static_cast<uint8_t>(e.where), e.value});
    }
    if (loop && !loopOffset) markLoop();
    plum::vgm::appendWait(file, &samples, endTicks, true);
    file.push_back(0x66);
    plum::vgm::put32(file, 0x18, static_cast<uint32_t>(samples));
    if (loopOffset) {
        plum::vgm::put32(file, 0x1C, static_cast<uint32_t>(loopOffset - 0x1C));
        plum::vgm::put32(file, 0x20, static_cast<uint32_t>(samples - loopAt));
    }
    plum::vgm::appendTag(file, {tag.title, "", tag.game, "", "WonderSwan", "", "", "", "", "plumemu", tag.notes});
    return plum::vgm::gzip(file);
}

bool isWonderSwanVgm(const std::vector<uint8_t>& file) {
    std::vector<uint8_t> d;
    if (!plum::vgm::gunzip(file, &d)) d = file;
    uint32_t version = 0;
    return plum::vgm::isVgm(d, &version) && version >= 0x171 && plum::vgm::get32(d, kHeaderClock) != 0;
}

bool renderVgm(const std::vector<uint8_t>& file, double seconds, int rate, std::vector<int16_t>* pcm, std::string* error) {
    std::vector<uint8_t> d;
    if (!plum::vgm::gunzip(file, &d)) d = file;
    uint32_t version = 0;
    plum::vgm::Layout layout;
    if (!plum::vgm::isVgm(d, &version) || !plum::vgm::readLayout(d, &layout, error)) {
        if (error && error->empty()) *error = "not a VGM";
        return false;
    }
    if (version < 0x171 || plum::vgm::get32(d, kHeaderClock) == 0) {
        if (error) *error = "not a WonderSwan VGM";
        return false;
    }
    std::vector<uint8_t> ram(0x10000, 0);
    Sound sound(ram.data());
    sound.reset();
    sound.setSampleRate(rate);
    const uint64_t endTicks = seconds > 0 ? static_cast<uint64_t>(seconds * plum::vgm::kTickRate) : layout.samples;
    uint64_t t = 0, ran = 0;  // ticks of the file; cycles run
    auto runTo = [&](uint64_t ticks) {
        const uint64_t clock = static_cast<uint64_t>(static_cast<double>(ticks) * kClockHz / plum::vgm::kTickRate);
        if (clock > ran) sound.run(static_cast<int64_t>(clock - ran));
        ran = std::max(ran, clock);
    };
    size_t at = layout.start;
    while (at < d.size() && t < endTicks) {
        const uint8_t c = d[at];
        if (c == 0x66) {
            if (!layout.loop || seconds <= 0) break;
            at = layout.loop;
            continue;
        }
        if (c == 0xBC && at + 3 <= d.size()) {
            runTo(t);
            if (!(d[at + 1] & 0x80)) sound.write(static_cast<uint8_t>(0x80 + (d[at + 1] & 0x1F)), d[at + 2]);
            at += 3;
        } else if (c == 0xC6 && at + 4 <= d.size()) {
            runTo(t);
            ram[static_cast<size_t>(d[at + 1] << 8 | d[at + 2])] = d[at + 3];
            at += 4;
        } else if (c == 0x61 && at + 3 <= d.size()) {
            t += static_cast<uint64_t>(d[at + 1] | d[at + 2] << 8);
            at += 3;
        } else if (c == 0x62 || c == 0x63) {
            t += c == 0x62 ? 735 : 882;
            ++at;
        } else if (c >= 0x70 && c <= 0x7F) {
            t += static_cast<uint64_t>(c - 0x6F);
            ++at;
        } else if (c == 0x67 && at + 7 <= d.size()) {
            at += 7 + plum::vgm::get32(d, at + 3);
        } else if (c >= 0x30 && c <= 0x3F) {
            at += 2;
        } else if ((c >= 0x40 && c <= 0x5F) || (c >= 0xA0 && c <= 0xBF)) {
            at += 3;
        } else if (c >= 0xC0 && c <= 0xDF) {
            at += 4;
        } else if (c >= 0xE0) {
            at += 5;
        } else {
            if (error) *error = "a command this player does not know";
            return false;
        }
    }
    runTo(endTicks);
    *pcm = sound.samples();
    return true;
}

}  // namespace plumws
