#include "score.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/sound_font.h"
#include "core/vgm_format.h"
#include "ym2610.h"

namespace plumneo {

namespace {

constexpr double kChipHz = Ym2610::kClockHz;
constexpr double kTickRate = 44100.0;     // VGM's
constexpr double kRateA = kChipHz / 432;  // ADPCM-A's 18.5 kHz
constexpr double kRateB = kChipHz / 144;  // ADPCM-B's at delta 65536
constexpr int kChannelSsg = 4, kChannelB = 7, kChannelA = 9;
constexpr int kBankB = 64, kBankSsg = 100;
constexpr int kDivision = 480;        // MIDI ticks a quarter note
constexpr double kTicksPerSecond = 960;  // at 120 bpm

int clampNote(double n) { return std::clamp(static_cast<int>(std::lround(n)), 0, 127); }
int noteOf(double hz) { return hz > 0 ? clampNote(69 + 12 * std::log2(hz / 440.0)) : -1; }
// An attenuation in dB as a MIDI velocity (a velocity's loudness goes as its square).
int velocityOf(double db) { return std::clamp(static_cast<int>(std::lround(127 * std::pow(10.0, -db / 40))), 1, 127); }

// The FM operators in register order (S1, S3, S2, S4 at offsets 0, 4, 8, 12): which are
// carriers in each algorithm.
constexpr int kSlotOffset[4] = {0, 8, 4, 12};  // S1, S2, S3, S4
constexpr bool kCarrier[8][4] = {{0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1},
                                 {0, 1, 0, 1}, {0, 1, 1, 1}, {0, 1, 1, 1}, {1, 1, 1, 1}};

// A YM2610 of its own, to sample the game's instruments from.
class Chip {
public:
    Chip(const std::vector<uint8_t>* a, const std::vector<uint8_t>* b, double rate) {
        ym_.setSampleRoms(a, b);
        ym_.setOutputRate(rate);
        ym_.reset();
    }
    void write(int port, int reg, int value) {
        ym_.write(port * 2, static_cast<uint8_t>(reg));
        ym_.write(port * 2 + 1, static_cast<uint8_t>(value));
    }
    // What it plays for `seconds` more, mono.
    std::vector<int16_t> run(double seconds) {
        clock_ += static_cast<uint64_t>(seconds * kChipHz);
        ym_.runUntil(clock_);
        const std::vector<int16_t>& s = ym_.samples();
        std::vector<int16_t> mono(s.size() / 2);
        for (size_t i = 0; i < mono.size(); ++i) mono[i] = static_cast<int16_t>((s[2 * i] + s[2 * i + 1]) / 2);
        ym_.clearSamples();
        return mono;
    }

private:
    Ym2610 ym_;
    uint64_t clock_ = 0;
};

void putVar(std::vector<uint8_t>& out, uint64_t v) {
    uint8_t bytes[10];
    int n = 0;
    bytes[n++] = v & 0x7F;
    while ((v >>= 7) != 0) bytes[n++] = static_cast<uint8_t>(0x80 | (v & 0x7F));
    while (n) out.push_back(bytes[--n]);
}

void putBig(std::vector<uint8_t>& out, uint32_t v, int bytes) {
    for (int s = (bytes - 1) * 8; s >= 0; s -= 8) out.push_back(static_cast<uint8_t>(v >> s));
}

struct Timed {
    uint64_t tick;
    std::vector<uint8_t> bytes;
};

std::vector<uint8_t> trackChunk(const std::vector<Timed>& events, uint64_t endTick) {
    std::vector<uint8_t> body;
    uint64_t last = 0;
    for (const Timed& e : events) {
        putVar(body, e.tick - last);
        last = e.tick;
        body.insert(body.end(), e.bytes.begin(), e.bytes.end());
    }
    putVar(body, std::max(endTick, last) - last);
    body.insert(body.end(), {0xFF, 0x2F, 0x00});
    std::vector<uint8_t> out = {'M', 'T', 'r', 'k'};
    putBig(out, static_cast<uint32_t>(body.size()), 4);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

std::vector<uint8_t> meta(int type, const std::string& text) {
    std::vector<uint8_t> b = {0xFF, static_cast<uint8_t>(type)};
    putVar(b, text.size());
    b.insert(b.end(), text.begin(), text.end());
    return b;
}

}  // namespace

bool NeoGeoScores::add(const std::vector<uint8_t>& vgz) {
    std::vector<uint8_t> d;
    if (!plum::vgm::gunzip(vgz, &d)) d = vgz;
    uint32_t version = 0;
    plum::vgm::Layout layout;
    std::string error;
    if (!plum::vgm::isVgm(d, &version) || !plum::vgm::readLayout(d, &layout, &error) || plum::vgm::get32(d, 0x4C) == 0)
        return false;

    Song song;
    std::array<uint8_t, 0x200> regs{};
    struct Voice {
        bool on = false;
        int note = 0;
        int program = -1;
        uint64_t ends = 0;  // ADPCM-B: when its sample runs out (0: it repeats)
    };
    std::array<Voice, 16> voices;
    uint64_t t = 0;
    auto program = [&](int ch, int p) {
        Voice& v = voices[static_cast<size_t>(ch)];
        if (v.program == p) return;
        v.program = p;
        song.events.push_back({t, ch, 2, p, 0});
    };
    auto off = [&](int ch, uint64_t at) {
        Voice& v = voices[static_cast<size_t>(ch)];
        if (!v.on) return;
        v.on = false;
        song.events.push_back({at, ch, 0, v.note, 0});
    };
    auto on = [&](int ch, int note, int velocity) {
        off(ch, t);
        Voice& v = voices[static_cast<size_t>(ch)];
        v.on = true;
        v.note = note;
        song.events.push_back({t, ch, 1, note, velocity});
    };
    auto keyFm = [&](uint8_t value) {
        const int ch = value & 7;
        const int midi = ch == 1 ? 0 : ch == 2 ? 1 : ch == 5 ? 2 : ch == 6 ? 3 : -1;
        if (midi < 0) return;
        if (!(value & 0xF0)) {
            off(midi, t);
            return;
        }
        const int base = (ch & 4 ? 0x100 : 0) + (ch & 3);
        const int alg = regs[static_cast<size_t>(base + 0xB0)] & 7;
        int loudest = 127;
        for (int s = 0; s < 4; ++s)
            if (kCarrier[alg][s]) loudest = std::min(loudest, regs[static_cast<size_t>(base + 0x40 + kSlotOffset[s])] & 0x7F);
        Patch p{};
        size_t k = 0;
        for (int row = 0x30; row <= 0x90; row += 0x10)
            for (int s = 0; s < 4; ++s) {
                int v = regs[static_cast<size_t>(base + row + kSlotOffset[s])];
                if (row == 0x40 && kCarrier[alg][s]) v = (v & 0x7F) - loudest;
                p[k++] = static_cast<uint8_t>(v);
            }
        p[28] = regs[static_cast<size_t>(base + 0xB0)];
        p[29] = regs[static_cast<size_t>(base + 0xB4)] & 0x37;
        const int index = patches_.emplace(p, static_cast<int>(patches_.size())).first->second;
        const int block = regs[static_cast<size_t>(base + 0xA4)] >> 3 & 7;
        const int fnum = (regs[static_cast<size_t>(base + 0xA4)] & 7) << 8 | regs[static_cast<size_t>(base + 0xA0)];
        const int note = noteOf(fnum * kChipHz / (144.0 * std::pow(2.0, 21 - block)));
        if (note < 0) return;
        program(midi, index);
        on(midi, note, velocityOf(loudest * 0.75));
    };
    auto ssg = [&] {
        for (int c = 0; c < 3; ++c) {
            const int ch = kChannelSsg + c;
            const int period = regs[static_cast<size_t>(2 * c)] | (regs[static_cast<size_t>(2 * c + 1)] & 0x0F) << 8;
            const int volume = regs[static_cast<size_t>(8 + c)];
            const bool tone = !(regs[7] >> c & 1);
            const bool sounds = tone && period > 0 && ((volume & 0x10) || (volume & 0x0F));
            const int note = sounds ? noteOf(kChipHz / 64.0 / period) : -1;
            Voice& v = voices[static_cast<size_t>(ch)];
            if (note < 0) {
                off(ch, t);
            } else if (!v.on || v.note != note) {
                program(ch, kBankSsg * 128);
                on(ch, note, velocityOf(volume & 0x10 ? 0 : (15 - (volume & 0x0F)) * 1.5));
            }
        }
    };
    auto keyA = [&](uint8_t value) {
        for (int c = 0; c < 6; ++c) {
            if (!(value >> c & 1)) continue;
            const uint32_t start = regs[static_cast<size_t>(0x110 + c)] | regs[static_cast<size_t>(0x118 + c)] << 8;
            const uint32_t end = regs[static_cast<size_t>(0x120 + c)] | regs[static_cast<size_t>(0x128 + c)] << 8;
            if (end < start) continue;
            const int index = drums_.emplace(std::make_pair(start, end), static_cast<int>(drums_.size())).first->second;
            program(kChannelA, index / 128);
            const double db = (31 - (regs[static_cast<size_t>(0x108 + c)] & 0x1F)) * 0.75 + (63 - (regs[0x101] & 0x3F)) * 0.75;
            const int key = index % 128;
            song.events.push_back({t, kChannelA, 1, key, velocityOf(db)});
            const double seconds = (end - start + 1) * 512.0 / kRateA;
            song.events.push_back({t + std::max<uint64_t>(1, static_cast<uint64_t>(seconds * kTickRate)), kChannelA, 0, key, 0});
        }
    };
    auto keyB = [&](uint8_t value) {
        if (!(value & 0x80)) {
            off(kChannelB, t);
            return;
        }
        const uint32_t start = regs[0x12] | regs[0x13] << 8, end = regs[0x14] | regs[0x15] << 8;
        const uint32_t delta = regs[0x19] | regs[0x1A] << 8;
        if (end < start || delta == 0) return;
        const auto it = samplesB_.emplace(std::make_pair(start, end), SampleB{static_cast<int>(samplesB_.size()), delta}).first;
        program(kChannelB, kBankB * 128 + it->second.index);
        on(kChannelB, clampNote(60 + 12 * std::log2(static_cast<double>(delta) / it->second.delta)),
           velocityOf(regs[0x1B] ? -20 * std::log10(regs[0x1B] / 255.0) : 96));
        const double seconds = (end - start + 1) * 512.0 / (kRateB * delta / 65536.0);
        voices[kChannelB].ends = value & 0x10 ? 0 : t + static_cast<uint64_t>(seconds * kTickRate);
    };

    size_t at = layout.start;
    while (at < d.size()) {
        if (layout.loop && at == layout.loop) song.loop = t;
        const uint8_t c = d[at];
        if (voices[kChannelB].on && voices[kChannelB].ends && t >= voices[kChannelB].ends) off(kChannelB, voices[kChannelB].ends);
        if (c == 0x66) break;
        if (c == 0x67 && at + 7 <= d.size()) {
            const uint8_t type = d[at + 2];
            const uint32_t size = plum::vgm::get32(d, at + 3);
            if (at + 7 + size > d.size() || size < 8) break;
            std::vector<uint8_t>* rom = type == 0x82 ? &romA_ : type == 0x83 ? &romB_ : nullptr;
            if (rom) {
                const uint32_t total = plum::vgm::get32(d, at + 7), start = plum::vgm::get32(d, at + 11);
                if (total <= 0x4000000 && rom->size() < total) rom->resize(total, 0);
                const uint32_t n = std::min<uint32_t>(size - 8, rom->size() > start ? static_cast<uint32_t>(rom->size()) - start : 0);
                std::copy_n(d.begin() + static_cast<std::ptrdiff_t>(at + 15), n, rom->begin() + start);
            }
            at += 7 + size;
        } else if ((c == 0x58 || c == 0x59) && at + 3 <= d.size()) {
            const int port = c - 0x58, reg = d[at + 1];
            const uint8_t value = d[at + 2];
            regs[static_cast<size_t>(port * 0x100 + reg)] = value;
            if (port == 0 && reg == 0x28) keyFm(value);
            else if (port == 0 && reg <= 0x0D) ssg();
            else if (port == 1 && reg == 0x00 && !(value & 0x80)) keyA(value);
            else if (port == 0 && reg == 0x10) keyB(value);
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
            return false;
        }
    }
    song.end = t;
    for (int ch = 0; ch < 16; ++ch) {
        const Voice& v = voices[static_cast<size_t>(ch)];
        off(ch, v.ends && v.ends < t ? v.ends : t);
    }
    for (Event& e : song.events) e.at = std::min(e.at, song.end);
    // In time; at the same time, notes end before others start.
    std::stable_sort(song.events.begin(), song.events.end(), [](const Event& a, const Event& b) {
        static const int kOrder[3] = {0, 2, 1};
        return a.at != b.at ? a.at < b.at : kOrder[a.kind] < kOrder[b.kind];
    });
    songs_.push_back(std::move(song));
    return true;
}

std::vector<uint8_t> NeoGeoScores::midi(size_t i, const std::string& title) const {
    if (i >= songs_.size()) return {};
    const Song& song = songs_[i];
    auto tick = [](uint64_t at) { return static_cast<uint64_t>(std::llround(at * kTicksPerSecond / kTickRate)); };
    const uint64_t endTick = tick(song.end);
    std::map<int, std::vector<Timed>> tracks;
    for (const Event& e : song.events) {
        std::vector<Timed>& tr = tracks[e.channel];
        const uint8_t ch = static_cast<uint8_t>(e.channel);
        const uint64_t at = tick(e.at);
        if (e.kind == 2) {
            if (e.channel != kChannelA) {
                tr.push_back({at, {static_cast<uint8_t>(0xB0 | ch), 0, static_cast<uint8_t>(std::min(e.value / 128, 127))}});
                tr.push_back({at, {static_cast<uint8_t>(0xB0 | ch), 32, 0}});
            }
            tr.push_back({at, {static_cast<uint8_t>(0xC0 | ch), static_cast<uint8_t>(e.value % 128)}});
        } else {
            tr.push_back({at, {static_cast<uint8_t>((e.kind ? 0x90 : 0x80) | ch), static_cast<uint8_t>(e.value),
                               static_cast<uint8_t>(e.kind ? e.velocity : 0)}});
        }
    }
    std::vector<Timed> conductor;
    conductor.push_back({0, meta(0x03, title)});
    conductor.push_back({0, {0xFF, 0x51, 0x03, 0x07, 0xA1, 0x20}});  // 120 bpm
    if (song.loop) {
        conductor.push_back({tick(song.loop), meta(0x06, "loopStart")});
        conductor.push_back({endTick, meta(0x06, "loopEnd")});
    }
    std::vector<uint8_t> out = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1};
    putBig(out, static_cast<uint32_t>(tracks.size() + 1), 2);
    putBig(out, kDivision, 2);
    const std::vector<uint8_t> first = trackChunk(conductor, endTick);
    out.insert(out.end(), first.begin(), first.end());
    for (auto& [ch, events] : tracks) {
        static const char* kNames[16] = {"FM 1", "FM 2", "FM 3", "FM 4", "SSG A", "SSG B", "SSG C", "ADPCM-B",
                                         "", "ADPCM-A", "", "", "", "", "", ""};
        events.insert(events.begin(), {0, meta(0x03, kNames[ch])});
        const std::vector<uint8_t> t = trackChunk(events, endTick);
        out.insert(out.end(), t.begin(), t.end());
    }
    return out;
}

std::vector<uint8_t> NeoGeoScores::soundFont(const std::string& name) const {
    plum::Sf2 sf2;
    char label[24];
    auto instrument = [&](const std::string& n, std::vector<plum::Sf2::Gen> gens, int bank, int program) {
        plum::Sf2::Instrument in;
        in.name = n;
        in.zones.push_back({std::move(gens)});
        sf2.instruments.push_back(std::move(in));
        sf2.presets.push_back({n, program, bank, static_cast<int>(sf2.instruments.size()) - 1});
    };

    // The FM patches: each held at A3 for a while, looped over whole periods at its end.
    constexpr double kRate = 44100;
    constexpr int kBlock = 4, kFnum = 519;
    const double hz = kFnum * kChipHz / (144.0 * std::pow(2.0, 21 - kBlock));
    for (const auto& [patch, index] : patches_) {
        Chip chip(&romA_, &romB_, kRate);
        chip.write(0, 0x22, 0);  // no LFO
        size_t k = 0;
        for (int row = 0x30; row <= 0x90; row += 0x10)
            for (int s = 0; s < 4; ++s) chip.write(0, row + 1 + kSlotOffset[s], patch[k++]);
        chip.write(0, 0xB1, patch[28]);
        chip.write(0, 0xB5, 0xC0 | patch[29]);
        chip.write(0, 0xA5, kBlock << 3 | kFnum >> 8);
        chip.write(0, 0xA1, kFnum & 0xFF);
        chip.write(0, 0x28, 0xF1);
        const std::vector<int16_t> pcm = chip.run(0.8);
        const double period = kRate / hz;
        int periods = 1;
        for (int n = 1; n <= 40; ++n)
            if (std::abs(n * period - std::round(n * period)) < std::abs(periods * period - std::round(periods * period))) periods = n;
        const size_t loop = static_cast<size_t>(std::lround(periods * period));
        std::snprintf(label, sizeof label, "FM %d", index);
        const int sample = sf2.addSample(label, pcm, kRate * 220.0 / hz, 57, pcm.size() > loop, static_cast<uint32_t>(pcm.size() - loop));
        // Its release: the slowest of its carriers'.
        const int alg = patch[28] & 7;
        int rr = 15;
        for (int s = 0; s < 4; ++s)
            if (kCarrier[alg][s]) rr = std::min(rr, patch[24 + s] & 0x0F);
        const double release = std::min(5.0, 0.01 * std::pow(std::sqrt(2.0), 15 - rr));
        instrument(label, {{43, 127 << 8}, {38, plum::timecents(release)}, {54, 1}, {53, static_cast<uint16_t>(sample)}},
                   index / 128, index % 128);
    }

    // The SSG's square: a period of 100 samples, A4 at 44 kHz.
    {
        std::vector<int16_t> square(100);
        for (size_t i = 0; i < square.size(); ++i) square[i] = static_cast<int16_t>(i < 50 ? 8000 : -8000);
        const int sample = sf2.addSample("SSG", square, 44000, 69, true, 0);
        instrument("SSG", {{43, 127 << 8}, {38, plum::timecents(0.02)}, {54, 1}, {53, static_cast<uint16_t>(sample)}}, kBankSsg, 0);
    }

    // ADPCM-B: each at the rate it was first played at, as C4.
    for (const auto& [range, b] : samplesB_) {
        Chip chip(&romA_, &romB_, kRate);
        chip.write(0, 0x11, 0xC0);
        chip.write(0, 0x12, range.first & 0xFF);
        chip.write(0, 0x13, range.first >> 8);
        chip.write(0, 0x14, range.second & 0xFF);
        chip.write(0, 0x15, range.second >> 8);
        chip.write(0, 0x19, b.delta & 0xFF);
        chip.write(0, 0x1A, b.delta >> 8);
        chip.write(0, 0x1B, 0xFF);
        chip.write(0, 0x10, 0x80);
        const double seconds = (range.second - range.first + 1) * 512.0 / (kRateB * b.delta / 65536.0);
        const std::vector<int16_t> pcm = chip.run(std::min(seconds, 30.0) + 0.01);
        std::snprintf(label, sizeof label, "ADPCM-B %d", b.index);
        const int sample = sf2.addSample(label, pcm, kRate, 60, false, 0);
        instrument(label, {{43, 127 << 8}, {38, plum::timecents(0.02)}, {54, 0}, {53, static_cast<uint16_t>(sample)}},
                   kBankB + b.index / 128, b.index % 128);
    }

    // ADPCM-A: drum kits, each sample at its key and at its own pitch.
    std::vector<plum::Sf2::Instrument> kits((drums_.size() + 127) / 128);
    for (const auto& [range, index] : drums_) {
        Chip chip(&romA_, &romB_, kRateA);
        chip.write(1, 0x01, 0x3F);
        chip.write(1, 0x08, 0xDF);
        chip.write(1, 0x10, range.first & 0xFF);
        chip.write(1, 0x18, range.first >> 8);
        chip.write(1, 0x20, range.second & 0xFF);
        chip.write(1, 0x28, range.second >> 8);
        chip.write(1, 0x00, 0x01);
        const double seconds = (range.second - range.first + 1) * 512.0 / kRateA;
        const std::vector<int16_t> pcm = chip.run(std::min(seconds, 20.0) + 0.005);
        std::snprintf(label, sizeof label, "ADPCM-A %d", index);
        const int key = index % 128;
        const int sample = sf2.addSample(label, pcm, kRateA, key, false, 0);
        kits[static_cast<size_t>(index / 128)].zones.push_back(
            {{{43, static_cast<uint16_t>(key | key << 8)}, {38, plum::timecents(0.05)}, {54, 0}, {53, static_cast<uint16_t>(sample)}}});
    }
    for (size_t k = 0; k < kits.size(); ++k) {
        std::snprintf(label, sizeof label, "ADPCM-A kit %d", static_cast<int>(k));
        kits[k].name = label;
        sf2.instruments.push_back(std::move(kits[k]));
        sf2.presets.push_back({label, static_cast<int>(k), 128, static_cast<int>(sf2.instruments.size()) - 1});
    }
    return sf2.write(name);
}

}  // namespace plumneo
