#include "vgm.h"

#include <algorithm>

#include "core/vgm_format.h"
#include "psg.h"

namespace plumpce {

namespace {

constexpr double kMasterHz = 21477272.0;
constexpr uint32_t kChipHz = 3579545;  // the PSG's clock, as VGM gives it

}  // namespace

void VgmRecorder::begin(const Psg& psg, uint64_t clock) {
    events_.clear();
    start_ = clock;
    recording_ = true;
    const Psg::State& st = psg.state();
    auto put = [this](uint8_t reg, uint8_t value) { events_.push_back({start_, reg, value}); };
    put(1, st.balance);
    put(8, st.lfoFrequency);
    put(9, static_cast<uint8_t>(st.lfoControl & 0x7F));
    for (int ch = 0; ch < Psg::kChannels; ++ch) {
        const Psg::Channel& c = st.channel[ch];
        put(0, static_cast<uint8_t>(ch));
        // The waveform: its write position back to the start (DDA on, the channel off),
        // then its 32 samples.
        put(4, 0x40);
        put(4, 0x00);
        for (uint8_t w : c.wave) put(6, w);
        put(2, static_cast<uint8_t>(c.frequency & 0xFF));
        put(3, static_cast<uint8_t>(c.frequency >> 8));
        put(5, c.balance);
        put(7, c.noise);
        put(4, c.control);
        if (c.control & 0x40) put(6, c.dda);
    }
    put(0, st.select);
}

void VgmRecorder::write(uint8_t reg, uint8_t value, uint64_t clock) {
    if (!recording_) return;
    events_.push_back({std::max(clock, start_), static_cast<uint8_t>(reg & 0x0F), value});
}

std::vector<uint8_t> VgmRecorder::finish(const Tag& tag, uint64_t end, uint64_t loop) const {
    auto ticks = [this](uint64_t clock) {
        return static_cast<uint64_t>(static_cast<double>(clock - std::min(clock, start_)) * plum::vgm::kTickRate / kMasterHz + 0.5);
    };
    std::vector<uint8_t> file(0x100, 0);
    std::copy_n("Vgm ", 4, file.begin());
    plum::vgm::put32(file, 0x08, 0x171);
    plum::vgm::put32(file, 0x34, 0x100 - 0x34);
    plum::vgm::put32(file, 0xA4, kChipHz);
    uint64_t samples = 0, loopAt = 0;
    size_t loopOffset = 0;
    const uint64_t endTicks = ticks(end);
    for (const Event& e : events_) {
        if (e.clock >= end) break;
        if (loop && !loopOffset && e.clock >= loop) {
            loopAt = std::min(ticks(loop), endTicks);
            plum::vgm::appendWait(file, &samples, loopAt, true);
            loopOffset = file.size();
        }
        plum::vgm::appendWait(file, &samples, ticks(e.clock), true);
        file.insert(file.end(), {0xB9, e.reg, e.value});
    }
    if (loop && !loopOffset) {
        loopAt = std::min(ticks(loop), endTicks);
        plum::vgm::appendWait(file, &samples, loopAt, true);
        loopOffset = file.size();
    }
    plum::vgm::appendWait(file, &samples, endTicks, true);
    file.push_back(0x66);
    plum::vgm::put32(file, 0x18, static_cast<uint32_t>(samples));
    if (loopOffset) {
        plum::vgm::put32(file, 0x1C, static_cast<uint32_t>(loopOffset - 0x1C));
        plum::vgm::put32(file, 0x20, static_cast<uint32_t>(samples - loopAt));
    }
    plum::vgm::appendTag(file, {tag.title, "", tag.game, "", "PC Engine", "", "", "", "", "plumemu", tag.notes});
    return plum::vgm::gzip(file);
}

bool isPcEngineVgm(const std::vector<uint8_t>& file) {
    std::vector<uint8_t> d;
    if (!plum::vgm::gunzip(file, &d)) d = file;
    uint32_t version = 0;
    return plum::vgm::isVgm(d, &version) && version >= 0x161 && plum::vgm::get32(d, 0xA4) != 0;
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
    if (version < 0x161 || plum::vgm::get32(d, 0xA4) == 0) {
        if (error) *error = "not a PC Engine VGM";
        return false;
    }
    Psg psg;
    psg.reset();
    psg.setSampleRate(rate);
    const uint64_t endTicks = seconds > 0 ? static_cast<uint64_t>(seconds * plum::vgm::kTickRate) : layout.samples;
    uint64_t t = 0, ran = 0;  // ticks of the file; master clocks run
    auto runTo = [&](uint64_t ticks) {
        const uint64_t clock = static_cast<uint64_t>(static_cast<double>(ticks) * kMasterHz / plum::vgm::kTickRate);
        if (clock > ran) psg.run(static_cast<int64_t>(clock - ran));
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
        if (c == 0xB9 && at + 3 <= d.size()) {
            runTo(t);
            if (!(d[at + 1] & 0x80)) psg.write(d[at + 1], d[at + 2]);  // (the second chip's: not played)
            at += 3;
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
            at += 7 + plum::vgm::get32(d, at + 3);  // a data block: none the PSG needs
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
    *pcm = psg.samples();
    return true;
}

}  // namespace plumpce
