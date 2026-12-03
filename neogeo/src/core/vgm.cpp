#include "vgm.h"

#include <algorithm>
#include <array>

#include "core/vgm_format.h"
#include "ym2610.h"

namespace plumneo {

namespace {

constexpr double kChipHz = 8000000.0;

// The registers that are not the sound's state: the timers (and their flags), the key-ons
// and ADPCM's starts and flag resets. A file starts without them.
bool stateRegister(int port, int reg) {
    if (port == 0) {
        if (reg >= 0x24 && reg <= 0x28) return false;  // timers, their control, FM key-on
        if (reg == 0x10 || reg == 0x1C) return false;  // ADPCM-B's start/stop, the flags' reset
        if (reg <= 0x0D) return true;                   // the SSG
        if (reg >= 0x11 && reg <= 0x1B) return true;    // ADPCM-B
        return reg == 0x22 || (reg >= 0x30 && reg <= 0xB6);
    }
    if (reg == 0x00) return false;  // ADPCM-A's key-on and dump
    if (reg >= 0x01 && reg <= 0x0D) return true;
    if (reg >= 0x10 && reg <= 0x2D) return true;
    return reg >= 0x30 && reg <= 0xB6;
}

struct Range {
    uint32_t start, end;  // bytes, end not included
};

// The parts of a V ROM a song plays, merged where they are close.
std::vector<Range> merged(std::vector<Range> r, size_t size) {
    for (Range& x : r) {
        x.start = static_cast<uint32_t>(std::min<size_t>(x.start, size));
        x.end = static_cast<uint32_t>(std::min<size_t>(x.end, size));
    }
    r.erase(std::remove_if(r.begin(), r.end(), [](const Range& x) { return x.end <= x.start; }), r.end());
    std::sort(r.begin(), r.end(), [](const Range& a, const Range& b) { return a.start < b.start; });
    std::vector<Range> out;
    for (const Range& x : r) {
        if (!out.empty() && x.start <= out.back().end + 0x1000) out.back().end = std::max(out.back().end, x.end);
        else out.push_back(x);
    }
    return out;
}

void dataBlock(std::vector<uint8_t>& d, uint8_t type, const std::vector<uint8_t>& rom, const Range& r) {
    d.insert(d.end(), {0x67, 0x66, type});
    plum::vgm::append32(d, 8 + (r.end - r.start));
    plum::vgm::append32(d, static_cast<uint32_t>(rom.size()));
    plum::vgm::append32(d, r.start);
    d.insert(d.end(), rom.begin() + r.start, rom.begin() + r.end);
}

}  // namespace

void VgmRecorder::begin(const Ym2610& ym) {
    events_.clear();
    start_ = ym.clockPosition();
    recording_ = true;
    for (int port = 0; port < 2; ++port)
        for (int reg = 0; reg < 0x100; ++reg)
            if (stateRegister(port, reg))
                events_.push_back({start_, static_cast<uint8_t>(port), static_cast<uint8_t>(reg), ym.reg(port * 0x100 + reg)});
    // Every FM channel's keys up (channels 1, 2, 5 and 6 are the YM2610's four).
    for (uint8_t ch : std::initializer_list<uint8_t>{1, 2, 5, 6}) events_.push_back({start_, 0, 0x28, ch});
}

void VgmRecorder::write(int port, uint8_t reg, uint8_t value, uint64_t clock) {
    if (!recording_) return;
    events_.push_back({std::max(clock, start_), static_cast<uint8_t>(port & 1), reg, value});
}

std::vector<uint8_t> VgmRecorder::finish(const Tag& tag, uint64_t end, uint64_t loop, const std::vector<uint8_t>& romA,
                                         const std::vector<uint8_t>& romB) const {
    auto ticks = [this](uint64_t clock) {
        return static_cast<uint64_t>(static_cast<double>(clock - std::min(clock, start_)) * plum::vgm::kTickRate / kChipHz + 0.5);
    };
    // Which samples it plays: each ADPCM key-on's start and end addresses, as the registers
    // say then.
    std::array<uint8_t, 0x200> regs{};
    std::vector<Range> usedA, usedB;
    for (const Event& e : events_) {
        if (e.clock >= end) break;
        regs[static_cast<size_t>(e.port * 0x100 + e.reg)] = e.value;
        auto word = [&regs](int lo, int hi) { return static_cast<uint32_t>(regs[static_cast<size_t>(lo)] | regs[static_cast<size_t>(hi)] << 8); };
        if (e.port == 1 && e.reg == 0x00 && !(e.value & 0x80)) {
            for (int ch = 0; ch < 6; ++ch)
                if (e.value & (1 << ch))
                    usedA.push_back({word(0x110 + ch, 0x118 + ch) << 8, (word(0x120 + ch, 0x128 + ch) << 8 | 0xFF) + 1});
        } else if (e.port == 0 && e.reg == 0x10 && (e.value & 0x80)) {
            usedB.push_back({word(0x12, 0x13) << 8, (word(0x14, 0x15) << 8 | 0xFF) + 1});
        }
    }
    const std::vector<uint8_t>& b = romB.empty() ? romA : romB;

    std::vector<uint8_t> file(0x100, 0);
    std::copy_n("Vgm ", 4, file.begin());
    plum::vgm::put32(file, 0x08, 0x171);
    plum::vgm::put32(file, 0x34, 0x100 - 0x34);
    plum::vgm::put32(file, 0x4C, static_cast<uint32_t>(kChipHz));  // the YM2610 (not the B)
    for (const Range& r : merged(usedA, romA.size())) dataBlock(file, 0x82, romA, r);
    for (const Range& r : merged(usedB, b.size())) dataBlock(file, 0x83, b, r);

    uint64_t samples = 0, loopAt = 0;
    size_t loopOffset = 0;
    const uint64_t endTicks = ticks(end);
    for (const Event& e : events_) {
        if (e.clock >= end) break;
        if (loop && !loopOffset && e.clock >= loop) {
            loopAt = std::min(ticks(loop), endTicks);
            plum::vgm::appendWait(file, &samples, loopAt, false);
            loopOffset = file.size();
        }
        plum::vgm::appendWait(file, &samples, ticks(e.clock), false);
        file.insert(file.end(), {static_cast<uint8_t>(0x58 + e.port), e.reg, e.value});
    }
    if (loop && !loopOffset) {
        loopAt = std::min(ticks(loop), endTicks);
        plum::vgm::appendWait(file, &samples, loopAt, false);
        loopOffset = file.size();
    }
    plum::vgm::appendWait(file, &samples, endTicks, false);
    file.push_back(0x66);
    plum::vgm::put32(file, 0x18, static_cast<uint32_t>(samples));
    if (loopOffset) {
        plum::vgm::put32(file, 0x1C, static_cast<uint32_t>(loopOffset - 0x1C));
        plum::vgm::put32(file, 0x20, static_cast<uint32_t>(samples - loopAt));
    }
    plum::vgm::appendTag(file, {tag.title, "", tag.game, "", "Neo Geo", "", "", "", "", "plumemu", tag.notes});
    return plum::vgm::gzip(file);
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
    if (plum::vgm::get32(d, 0x4C) == 0) {
        if (error) *error = "not a YM2610 VGM";
        return false;
    }
    std::vector<uint8_t> romA, romB;
    Ym2610 ym;
    ym.setSampleRoms(&romA, &romB);
    ym.setOutputRate(rate);
    const uint64_t endTicks = seconds > 0 ? static_cast<uint64_t>(seconds * plum::vgm::kTickRate) : layout.samples;
    uint64_t t = 0;
    auto runTo = [&](uint64_t ticks) { ym.runUntil(static_cast<uint64_t>(static_cast<double>(ticks) * kChipHz / plum::vgm::kTickRate)); };
    size_t at = layout.start;
    while (at < d.size() && t < endTicks) {
        const uint8_t c = d[at];
        if (c == 0x66) {
            if (!layout.loop || seconds <= 0) break;
            at = layout.loop;
            continue;
        }
        if (c == 0x67 && at + 7 <= d.size()) {
            const uint8_t type = d[at + 2];
            const uint32_t size = plum::vgm::get32(d, at + 3);
            if (at + 7 + size > d.size() || size < 8) break;
            std::vector<uint8_t>* rom = type == 0x82 ? &romA : type == 0x83 ? &romB : nullptr;
            if (rom) {
                const uint32_t total = plum::vgm::get32(d, at + 7), start = plum::vgm::get32(d, at + 11);
                if (rom->size() < total) rom->resize(total, 0);
                const uint32_t n = std::min<uint32_t>(size - 8, total > start ? total - start : 0);
                std::copy_n(d.begin() + static_cast<std::ptrdiff_t>(at + 15), n, rom->begin() + start);
            }
            at += 7 + size;
        } else if ((c == 0x58 || c == 0x59) && at + 3 <= d.size()) {
            runTo(t);
            ym.write((c - 0x58) * 2, d[at + 1]);
            ym.write((c - 0x58) * 2 + 1, d[at + 2]);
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
        } else {
            if (error) *error = "a command this player does not know";
            return false;
        }
    }
    runTo(endTicks);
    *pcm = ym.samples();
    return true;
}

}  // namespace plumneo
