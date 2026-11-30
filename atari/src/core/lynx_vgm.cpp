#include "lynx_vgm.h"

#include <algorithm>

#include "core/vgm_format.h"
#include "lynx.h"

namespace plumatari {

namespace {

constexpr double kTicksHz = Lynx::kClockHz;
constexpr uint32_t kMikeyHz = 16000000;
constexpr size_t kClockAt = 0xE4;

}  // namespace

void LynxVgmRecorder::begin(Lynx& lynx, uint64_t clock) {
    events_.clear();
    start_ = clock;
    recording_ = true;
    auto put = [&](uint8_t reg) { events_.push_back({start_, reg, lynx.soundRegister(reg)}); };
    put(0x50);
    for (int ch = 0; ch < 4; ++ch) {
        const uint8_t r = static_cast<uint8_t>(0x20 + 8 * ch);
        // Its volume, taps and output, the shift register (low, then high with the control
        // B), the reload and count, and last its control A, which sets it counting.
        for (int k : {0, 1, 2, 3, 7, 4, 6, 5}) put(static_cast<uint8_t>(r + k));
    }
}

void LynxVgmRecorder::write(uint8_t reg, uint8_t value, uint64_t clock) {
    if (!recording_) return;
    events_.push_back({std::max(clock, start_), reg, value});
}

std::vector<uint8_t> LynxVgmRecorder::finish(const Tag& tag, uint64_t end, uint64_t loop) const {
    auto ticks = [this](uint64_t clock) {
        return static_cast<uint64_t>(static_cast<double>(clock - std::min(clock, start_)) * plum::vgm::kTickRate / kTicksHz + 0.5);
    };
    std::vector<uint8_t> file(0x100, 0);
    std::copy_n("Vgm ", 4, file.begin());
    plum::vgm::put32(file, 0x08, 0x172);
    plum::vgm::put32(file, 0x34, 0x100 - 0x34);
    plum::vgm::put32(file, kClockAt, kMikeyHz);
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
        file.insert(file.end(), {0x40, e.reg, e.value});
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
    plum::vgm::appendTag(file, {tag.title, "", tag.game, "", "Atari Lynx", "", "", "", "", "plumemu", tag.notes});
    return plum::vgm::gzip(file);
}

bool isLynxVgm(const std::vector<uint8_t>& file) {
    std::vector<uint8_t> d;
    if (!plum::vgm::gunzip(file, &d)) d = file;
    uint32_t version = 0;
    return plum::vgm::isVgm(d, &version) && version >= 0x172 && plum::vgm::get32(d, 0x34) + 0x34 > kClockAt &&
           plum::vgm::get32(d, kClockAt) != 0;
}

bool renderLynxVgm(const std::vector<uint8_t>& file, double seconds, int rate, std::vector<int16_t>* pcm, std::string* error) {
    std::vector<uint8_t> d;
    if (!plum::vgm::gunzip(file, &d)) d = file;
    plum::vgm::Layout layout;
    if (!isLynxVgm(d) || !plum::vgm::readLayout(d, &layout, error)) {
        if (error && error->empty()) *error = "not a Lynx VGM";
        return false;
    }
    // Mikey alone: a Lynx with no cartridge, its timers stopped, only its sound written.
    Lynx lynx;
    lynx.setSampleRate(rate);
    const uint64_t endTicks = seconds > 0 ? static_cast<uint64_t>(seconds * plum::vgm::kTickRate) : layout.samples;
    uint64_t t = 0, ran = 0;  // ticks of the file; the system's ticks run
    auto runTo = [&](uint64_t ticks) {
        const uint64_t clock = static_cast<uint64_t>(static_cast<double>(ticks) * kTicksHz / plum::vgm::kTickRate);
        if (clock > ran) lynx.runSound(static_cast<int>(clock - ran));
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
        if (c == 0x40 && at + 3 <= d.size()) {
            runTo(t);
            lynx.soundWrite(d[at + 1], d[at + 2]);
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
            at += 7 + plum::vgm::get32(d, at + 3);
        } else if (c >= 0x30 && c <= 0x3F) {
            at += 2;
        } else if ((c >= 0x41 && c <= 0x5F) || (c >= 0xA0 && c <= 0xBF)) {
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
    *pcm = lynx.audioSamples();
    return true;
}

}  // namespace plumatari
