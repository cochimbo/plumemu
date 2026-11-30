#include "m4a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <cstdio>
#include <set>

#include "core/i18n.h"

namespace plumnin::m4a {

namespace {

constexpr uint32_t kRomBase = 0x08000000;
// The driver's tick runs once a frame, the console's (280896 cycles of 16.78 MHz).
constexpr double kFrameHz = 16777216.0 / 280896.0;
constexpr int kMaxTracks = 16;

// The lengths of the waits and the notes, by their command (W00-W96, N01-N96).
constexpr uint8_t kLengths[49] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16,
                                  17, 18, 19, 20, 21, 22, 23, 24, 28, 30, 32, 36, 40, 42, 44, 48, 52,
                                  54, 56, 60, 64, 66, 68, 72, 76, 78, 80, 84, 88, 90, 92, 96};

// The cartridge as the driver reads it, by address: what is outside it reads as 0.
struct Rom {
    const std::vector<uint8_t>& d;
    bool has(uint32_t a, uint32_t n = 1) const {
        return a >= kRomBase && a - kRomBase <= d.size() && n <= d.size() - (a - kRomBase);
    }
    uint8_t u8(uint32_t a) const { return has(a) ? d[a - kRomBase] : 0; }
    uint16_t u16(uint32_t a) const { return static_cast<uint16_t>(u8(a) | u8(a + 1) << 8); }
    uint32_t u32(uint32_t a) const { return static_cast<uint32_t>(u16(a) | static_cast<uint32_t>(u16(a + 2)) << 16); }
    bool pointer(uint32_t v) const { return has(v); }
};

// ---------------------------------------------------------------------------------------
// The sequencer: the tracks' commands, a tick at a time, as the driver reads them.

enum class Control { Voice, Volume, Pan, Bend, BendRange, LfoSpeed, LfoDelay, Mod, ModType, Tune };

struct Listener {
    virtual ~Listener() = default;
    // A note: `ticks` long, or held (-1) until endTie().
    virtual void note(int track, int key, int velocity, int ticks) = 0;
    virtual void endTie(int track, int key) = 0;
    virtual void control(int, Control, int) {}
    virtual void tempo(int) {}
};

struct Track {
    uint32_t pc = 0;
    int wait = 0;
    uint8_t running = 0;
    uint32_t stack[3] = {};
    int depth = 0, repeat = 0;
    int keyShift = 0, voice = 0, volume = 100, pan = 0, bend = 0, bendRange = 2;
    int lfoSpeed = 22, lfoDelay = 0, mod = 0, modType = 0, tune = 0;
    int key = 60, velocity = 127;
    bool ended = false;
    std::map<uint32_t, long> seen;  // the commands run so far, at their first tick
    long loopFrom = -1, loopTo = -1;  // the first jump back: its tick and its target's
};

class Sequencer {
public:
    Sequencer(const Rom& rom, uint32_t header, Listener* listener) : rom_(rom), listener_(listener) {
        const int count = std::min<int>(rom.u8(header), kMaxTracks);
        tracks_.resize(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i) tracks_[static_cast<size_t>(i)].pc = rom.u32(header + 8 + 4 * static_cast<uint32_t>(i));
    }
    std::vector<Track>& tracks() { return tracks_; }
    long ticks() const { return tick_; }
    int bpm() const { return bpm_; }
    void setListener(Listener* l) { listener_ = l; }
    // Whether every track has ended or gone back to its loop once.
    bool measured() const {
        for (const Track& t : tracks_)
            if (!t.ended && t.loopFrom < 0) return false;
        return true;
    }
    bool ended() const {
        for (const Track& t : tracks_)
            if (!t.ended) return false;
        return true;
    }
    // The loop of the whole song: that of the track whose loop ends last.
    bool loop(long* from, long* to) const {
        long best = -1;
        for (const Track& t : tracks_)
            if (t.loopFrom > best) {
                best = t.loopFrom;
                *from = t.loopTo;
                *to = t.loopFrom;
            }
        return best > 0 && *to > *from;
    }
    void tick() {
        for (size_t i = 0; i < tracks_.size(); ++i) {
            Track& t = tracks_[i];
            int guard = 0;
            while (!t.ended && t.wait == 0) {
                if (++guard > 4096) t.ended = true;
                else step(static_cast<int>(i), t);
            }
            if (t.wait > 0) --t.wait;
        }
        ++tick_;
    }

private:
    uint8_t arg(Track& t) { return rom_.u8(t.pc++); }

    void step(int index, Track& t) {
        if (!rom_.has(t.pc)) {
            t.ended = true;
            return;
        }
        t.seen.emplace(t.pc, tick_);
        uint8_t cmd = rom_.u8(t.pc);
        if (cmd < 0x80) {
            cmd = t.running;  // the last command again, with this as its first argument
            if (cmd < 0xBD) {
                t.ended = true;
                return;
            }
        } else {
            ++t.pc;
            if (cmd >= 0xBD) t.running = cmd;
        }
        if (cmd <= 0xB0) {
            t.wait = kLengths[cmd - 0x80];
            return;
        }
        if (cmd >= 0xCF) {
            // A note, N01-N96 (or TIE): then its key, velocity and extra length if given.
            int extra = 0;
            if (rom_.u8(t.pc) < 0x80) {
                t.key = arg(t);
                if (rom_.u8(t.pc) < 0x80) {
                    t.velocity = arg(t);
                    if (rom_.u8(t.pc) < 0x80) extra = arg(t);
                }
            }
            const int key = std::clamp(t.key + t.keyShift, 0, 127);
            if (listener_) listener_->note(index, key, t.velocity, cmd == 0xCF ? -1 : kLengths[cmd - 0xCF] + extra);
            return;
        }
        switch (cmd) {
        case 0xB1: t.ended = true; return;  // FINE
        case 0xB2: {                        // GOTO
            const uint32_t to = rom_.u32(t.pc);
            const auto seen = t.seen.find(to);
            if (seen != t.seen.end() && t.loopFrom < 0) {
                t.loopFrom = tick_;
                t.loopTo = seen->second;
            }
            t.pc = to;
            if (seen == t.seen.end() && !rom_.has(to)) t.ended = true;
            return;
        }
        case 0xB3:  // PATT
            if (t.depth < 3) {
                t.stack[t.depth++] = t.pc + 4;
                t.pc = rom_.u32(t.pc);
            } else {
                t.pc += 4;
            }
            return;
        case 0xB4:  // PEND
            if (t.depth > 0) t.pc = t.stack[--t.depth];
            return;
        case 0xB5: {  // REPT
            const int count = arg(t);
            const uint32_t to = rom_.u32(t.pc);
            if (count == 0 || ++t.repeat < count) {
                t.pc = to;
            } else {
                t.repeat = 0;
                t.pc += 4;
            }
            return;
        }
        case 0xB9: {  // MEMACC: what the game reads back, not the music
            const int op = arg(t);
            t.pc += 2;
            if (op >= 6) t.pc += 4;
            return;
        }
        case 0xBA: arg(t); return;  // PRIO
        case 0xBB:
            bpm_ = arg(t) * 2;
            if (listener_) listener_->tempo(bpm_);
            return;
        case 0xBC: t.keyShift = static_cast<int8_t>(arg(t)); return;
        case 0xBD: set(index, t.voice, Control::Voice, arg(t)); return;
        case 0xBE: set(index, t.volume, Control::Volume, arg(t)); return;
        case 0xBF: set(index, t.pan, Control::Pan, arg(t) - 64); return;
        case 0xC0: set(index, t.bend, Control::Bend, arg(t) - 64); return;
        case 0xC1: set(index, t.bendRange, Control::BendRange, arg(t)); return;
        case 0xC2: set(index, t.lfoSpeed, Control::LfoSpeed, arg(t)); return;
        case 0xC3: set(index, t.lfoDelay, Control::LfoDelay, arg(t)); return;
        case 0xC4: set(index, t.mod, Control::Mod, arg(t)); return;
        case 0xC5: set(index, t.modType, Control::ModType, arg(t)); return;
        case 0xC8: set(index, t.tune, Control::Tune, arg(t) - 64); return;
        case 0xCD: {  // XCMD: the driver's extensions, which change little
            const int sub = arg(t);
            t.pc += sub == 0 ? 4 : 1;
            return;
        }
        case 0xCE: {  // EOT
            if (rom_.u8(t.pc) < 0x80) t.key = arg(t);
            if (listener_) listener_->endTie(index, std::clamp(t.key + t.keyShift, 0, 127));
            return;
        }
        default: t.ended = true; return;  // not a command
        }
    }
    void set(int index, int& field, Control what, int value) {
        field = value;
        if (listener_) listener_->control(index, what, value);
    }

    const Rom& rom_;
    Listener* listener_;
    std::vector<Track> tracks_;
    long tick_ = 0;
    int bpm_ = 150;
};

// The frames of the song as the driver plays it: each adds its tempo to a count, and each
// 150 of it is a tick.
struct Clock {
    int count = 0;
    template <class F> void frame(Sequencer& s, F&& tick) {
        count += s.bpm();
        while (count >= 150) {
            count -= 150;
            tick();
        }
    }
};

bool headerOk(const Rom& rom, uint32_t h) {
    if (!rom.has(h, 8) || (h & 3)) return false;
    const int count = rom.u8(h);
    if (count == 0) return true;  // an empty entry
    if (count > kMaxTracks || rom.u8(h + 1) != 0) return false;
    const uint32_t vg = rom.u32(h + 4);
    if (!rom.pointer(vg) || (vg & 3)) return false;
    for (int i = 0; i < count; ++i) {
        const uint32_t t = rom.u32(h + 8 + 4 * static_cast<uint32_t>(i));
        if (!rom.pointer(t) || rom.u8(t) < 0x80) return false;
    }
    return true;
}

// How many entries of a song table start at `at` (0 if it is not one).
int tableLength(const Rom& rom, uint32_t at) {
    int n = 0;
    while (rom.has(at + 8u * static_cast<uint32_t>(n), 8)) {
        const uint32_t e = at + 8u * static_cast<uint32_t>(n);
        const uint32_t h = rom.u32(e);
        if (!rom.pointer(h) || rom.u16(e + 4) > 31 || !headerOk(rom, h)) break;
        ++n;
    }
    return n;
}

}  // namespace

bool findSongTable(const std::vector<uint8_t>& data, uint32_t* address, int* count) {
    const Rom rom{data};
    // m4aSongNumStart: its literal pool has the table.
    static const uint8_t kSig[] = {0x00, 0xB5, 0x00, 0x04, 0x07, 0x4A, 0x08, 0x49, 0x40, 0x0B, 0x40, 0x18, 0x83, 0x88, 0x59,
                                   0x00, 0xC9, 0x18, 0x89, 0x00, 0x89, 0x18, 0x0A, 0x68, 0x01, 0x68, 0x10, 0x1C, 0x00, 0xF0};
    const auto it = std::search(data.begin(), data.end(), std::begin(kSig), std::end(kSig));
    if (it != data.end()) {
        const uint32_t at = rom.u32(kRomBase + static_cast<uint32_t>(it - data.begin()) + 40);
        const int n = tableLength(rom, at);
        if (n > 0) {
            *address = at;
            *count = n;
            return true;
        }
    }
    // Without it (a driver built otherwise): the longest run of entries that look like songs.
    int best = 0;
    uint32_t bestAt = 0;
    for (size_t o = 0; o + 16 <= data.size();) {
        const int n = tableLength(rom, kRomBase + static_cast<uint32_t>(o));
        if (n > best) {
            best = n;
            bestAt = kRomBase + static_cast<uint32_t>(o);
        }
        o += n ? 8 * static_cast<size_t>(n) + 4 : 4;
    }
    if (best < 4) return false;
    *address = bestAt;
    *count = best;
    return true;
}

namespace {

struct NoteCount : Listener {
    int notes = 0;
    void note(int, int, int, int) override { ++notes; }
    void endTie(int, int) override {}
};

// Its notes, how long it lasts and where it loops.
int measure(const Rom& rom, Song& song) {
    NoteCount count;
    Sequencer seq(rom, song.header, &count);
    Clock clock;
    std::vector<long> tickFrame;
    long frames = 0;
    const long maxFrames = static_cast<long>(20 * 60 * kFrameHz);
    while (frames < maxFrames && !seq.measured()) {
        clock.frame(seq, [&] {
            tickFrame.push_back(frames);
            seq.tick();
        });
        ++frames;
    }
    long from = 0, to = 0;
    if (seq.loop(&from, &to) && to < static_cast<long>(tickFrame.size())) {
        song.loopStart = static_cast<double>(tickFrame[static_cast<size_t>(from)]) / kFrameHz;
        song.seconds = static_cast<double>(tickFrame[static_cast<size_t>(to)]) / kFrameHz;
        song.loopSeconds = song.seconds - song.loopStart;
    } else {
        song.seconds = static_cast<double>(frames) / kFrameHz;
    }
    return count.notes;
}

}  // namespace

bool findSongs(const std::vector<uint8_t>& data, std::vector<Song>* songs, std::string* error) {
    songs->clear();
    uint32_t table = 0;
    int count = 0;
    if (!findSongTable(data, &table, &count)) {
        if (error) *error = tr("no tiene el programa de sonido m4a de Nintendo, el único que se sabe leer");
        return false;
    }
    const Rom rom{data};
    std::set<uint32_t> seen;
    for (int n = 0; n < count; ++n) {
        const uint32_t e = table + 8u * static_cast<uint32_t>(n);
        Song s;
        s.number = n;
        s.header = rom.u32(e);
        s.player = rom.u16(e + 4);
        s.tracks = rom.u8(s.header);
        s.voiceGroup = rom.u32(s.header + 4);
        if (s.tracks == 0 || !seen.insert(s.header).second) continue;
        const int notes = measure(rom, s);
        // (A fanfare is music; a sound effect is short, or has few notes.)
        const bool music = s.loopSeconds > 0 ? s.tracks >= 2 && s.loopSeconds >= 4 && notes >= 16
                                             : s.tracks >= 3 && s.seconds >= 5 && notes >= 24;
        if (music) songs->push_back(s);
    }
    if (songs->empty() && error) *error = tr("su tabla de canciones solo tiene efectos de sonido");
    return !songs->empty();
}

// ---------------------------------------------------------------------------------------
// The instruments.

namespace {

enum class Kind { None, Sample, Square, Wave, Noise, Split, Drums };

struct Voice {
    Kind kind = Kind::None;
    uint8_t type = 0, key = 60, pan = 0;
    uint32_t pointer = 0, keyMap = 0;
    uint8_t duty = 2, attack = 0, decay = 0, sustain = 0, release = 0;
    bool fixed = false;  // a sample at its own rate, whatever the key
};

Voice readVoice(const Rom& rom, uint32_t group, int program) {
    Voice v;
    const uint32_t a = group + 12u * static_cast<uint32_t>(program & 127);
    if (!rom.has(a, 12)) return v;
    v.type = rom.u8(a);
    v.key = rom.u8(a + 1);
    v.pan = rom.u8(a + 3);
    v.pointer = rom.u32(a + 4);
    v.keyMap = rom.u32(a + 8);
    v.attack = rom.u8(a + 8);
    v.decay = rom.u8(a + 9);
    v.sustain = rom.u8(a + 10);
    v.release = rom.u8(a + 11);
    if (v.type == 0x80) {
        v.kind = rom.pointer(v.pointer) ? Kind::Drums : Kind::None;
    } else if (v.type == 0x40) {
        v.kind = rom.pointer(v.pointer) && rom.has(v.keyMap, 128) ? Kind::Split : Kind::None;
    } else {
        switch (v.type & 7) {
        case 0:
            v.fixed = (v.type & 8) != 0;
            v.kind = rom.has(v.pointer, 16) && rom.has(v.pointer + 16, rom.u32(v.pointer + 12)) &&
                             rom.u32(v.pointer + 12) <= 0x400000
                         ? Kind::Sample
                         : Kind::None;
            break;
        case 1:
        case 2:
            v.kind = Kind::Square;
            v.duty = static_cast<uint8_t>(v.pointer & 3);
            break;
        case 3: v.kind = rom.has(v.pointer, 16) ? Kind::Wave : Kind::None; break;
        case 4:
            v.kind = Kind::Noise;
            v.duty = static_cast<uint8_t>(v.pointer & 1);  // 1: the short (7 bit) noise
            break;
        default: break;
        }
    }
    return v;
}

// What plays `key` on a voice: itself, or its key split's or drum kit's sound for it (with
// the key the drum plays at).
Voice resolve(const Rom& rom, const Voice& v, int* key) {
    if (v.kind == Kind::Split) {
        const Voice sub = readVoice(rom, v.pointer, rom.u8(v.keyMap + static_cast<uint32_t>(*key)));
        return sub.kind == Kind::Split || sub.kind == Kind::Drums ? Voice{} : sub;
    }
    if (v.kind == Kind::Drums) {
        const Voice sub = readVoice(rom, v.pointer, *key);
        *key = sub.key;
        return sub.kind == Kind::Split || sub.kind == Kind::Drums ? Voice{} : sub;
    }
    return v;
}

// A sample: its 8-bit PCM (or the compressed kind some games use), its rate at key 60 and loop.
struct Sample {
    std::vector<int8_t> pcm;
    double rate = 13379;
    bool looped = false;
    uint32_t loopStart = 0;
};

const Sample& sampleAt(const Rom& rom, uint32_t at, std::map<uint32_t, Sample>& cache) {
    const auto it = cache.find(at);
    if (it != cache.end()) return it->second;
    Sample& s = cache[at];
    const uint16_t type = rom.u16(at);
    s.looped = (rom.u16(at + 2) & 0x4000) != 0;
    const uint32_t freq = rom.u32(at + 4);
    s.rate = freq ? freq / 1024.0 : 13379.0;
    const uint32_t size = std::min<uint32_t>(rom.u32(at + 12), 0x400000);
    s.loopStart = std::min(rom.u32(at + 8), size);
    if (type == 1) {
        // Compressed: blocks of 64 samples in 33 bytes, the first sample given and each
        // other one a step from the last (a nibble each, the low one first).
        static const int8_t kDelta[16] = {0, 1, 4, 9, 16, 25, 36, 49, -64, -49, -36, -25, -16, -9, -4, -1};
        s.pcm.reserve(size);
        int value = 0;
        for (uint32_t n = 0; n < size; ++n) {
            const uint32_t block = at + 16 + n / 64 * 33, i = n % 64;
            if (!rom.has(block, 33)) break;
            if (i == 0) {
                value = static_cast<int8_t>(rom.u8(block));
            } else {
                const uint8_t b = rom.u8(block + 1 + i / 2);
                value = static_cast<int8_t>(value + kDelta[(i & 1) ? b & 15 : b >> 4]);
            }
            s.pcm.push_back(static_cast<int8_t>(value));
        }
    } else {
        s.pcm.resize(size);
        for (uint32_t n = 0; n < size; ++n) s.pcm[n] = static_cast<int8_t>(rom.u8(at + 16 + n));
    }
    if (s.loopStart >= s.pcm.size()) s.looped = false;
    return s;
}

// ---------------------------------------------------------------------------------------
// The MIDI file.

void putVar(std::vector<uint8_t>& out, uint32_t v) {
    uint8_t bytes[5];
    int n = 0;
    bytes[n++] = v & 0x7F;
    while ((v >>= 7) != 0) bytes[n++] = static_cast<uint8_t>(0x80 | (v & 0x7F));
    while (n) out.push_back(bytes[--n]);
}

void put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<uint8_t>(v >> s));
}

struct MidiEvent {
    long tick;
    int order;  // within the tick: note offs first
    std::vector<uint8_t> bytes;
};

class MidiWriter : public Listener {
public:
    MidiWriter(int tracks, int bank) : tracks_(static_cast<size_t>(tracks) + 1), bank_(bank) {}
    Sequencer* seq = nullptr;

    static int channelOf(int track) { return track < 9 ? track : std::min(track + 1, 15); }

    void start() {
        for (int t = 0; t + 1 < static_cast<int>(tracks_.size()); ++t) {
            const int c = channelOf(t);
            add(t + 1, 0, 1, {static_cast<uint8_t>(0xB0 | c), 0, static_cast<uint8_t>(std::min(bank_, 127))});
            add(t + 1, 0, 1, {static_cast<uint8_t>(0xB0 | c), 32, 0});
            // The bend's range: two semitones, as the driver's.
            add(t + 1, 0, 1, {static_cast<uint8_t>(0xB0 | c), 101, 0});
            add(t + 1, 0, 1, {static_cast<uint8_t>(0xB0 | c), 100, 0});
            add(t + 1, 0, 1, {static_cast<uint8_t>(0xB0 | c), 6, 2});
            add(t + 1, 0, 1, {static_cast<uint8_t>(0xC0 | c), 0});
            add(t + 1, 0, 1, {static_cast<uint8_t>(0xB0 | c), 7, 100});
        }
        tempo(150);
    }
    void note(int track, int key, int velocity, int ticks) override {
        const int c = channelOf(track);
        const long now = seq->ticks();
        add(track + 1, now, 2, {static_cast<uint8_t>(0x90 | c), static_cast<uint8_t>(key), static_cast<uint8_t>(std::max(velocity, 1))});
        if (ticks >= 0) offs_.push_back({track, key, now + std::max(ticks, 1), false});
        else offs_.push_back({track, key, -1, true});
    }
    void endTie(int track, int key) override {
        for (Off& o : offs_)
            if (o.tie && o.track == track && o.key == key && o.tick < 0) {
                o.tick = seq->ticks();
                break;
            }
    }
    void control(int track, Control what, int value) override {
        const uint8_t s = static_cast<uint8_t>(0xB0 | channelOf(track));
        const long now = seq->ticks();
        switch (what) {
        case Control::Voice: add(track + 1, now, 1, {static_cast<uint8_t>(0xC0 | channelOf(track)), static_cast<uint8_t>(value & 127)}); break;
        case Control::Volume: add(track + 1, now, 1, {s, 7, static_cast<uint8_t>(std::clamp(value, 0, 127))}); break;
        case Control::Pan: add(track + 1, now, 1, {s, 10, static_cast<uint8_t>(std::clamp(value + 64, 0, 127))}); break;
        case Control::Bend: {
            const int v = std::clamp(8192 + value * 128, 0, 16383);
            add(track + 1, now, 1, {static_cast<uint8_t>(0xE0 | channelOf(track)), static_cast<uint8_t>(v & 127), static_cast<uint8_t>(v >> 7)});
            break;
        }
        case Control::BendRange:
            add(track + 1, now, 1, {s, 101, 0});
            add(track + 1, now, 1, {s, 100, 0});
            add(track + 1, now, 1, {s, 6, static_cast<uint8_t>(std::clamp(value, 0, 127))});
            break;
        case Control::Mod: add(track + 1, now, 1, {s, 1, static_cast<uint8_t>(std::clamp(value, 0, 127))}); break;
        case Control::LfoSpeed: add(track + 1, now, 1, {s, 76, static_cast<uint8_t>(std::clamp(value, 0, 127))}); break;
        case Control::LfoDelay: add(track + 1, now, 1, {s, 78, static_cast<uint8_t>(std::clamp(value, 0, 127))}); break;
        default: break;
        }
    }
    void tempo(int bpm) override {
        const uint32_t us = static_cast<uint32_t>(60000000.0 / std::max(bpm, 1));
        add(0, seq ? seq->ticks() : 0, 1, {0xFF, 0x51, 3, static_cast<uint8_t>(us >> 16), static_cast<uint8_t>(us >> 8), static_cast<uint8_t>(us)});
    }
    void marker(long tick, const std::string& text) {
        std::vector<uint8_t> b = {0xFF, 0x06};
        putVar(b, static_cast<uint32_t>(text.size()));
        b.insert(b.end(), text.begin(), text.end());
        add(0, tick, 3, b);
    }
    void name(int track, const std::string& text) {
        std::vector<uint8_t> b = {0xFF, 0x03};
        putVar(b, static_cast<uint32_t>(text.size()));
        b.insert(b.end(), text.begin(), text.end());
        add(track, 0, -1, b);
    }
    // Every note still sounding stops at `end`; the file.
    std::vector<uint8_t> finish(long end) {
        for (const Off& o : offs_) {
            const long at = o.tick < 0 || o.tick > end ? end : o.tick;
            add(o.track + 1, at, 0, {static_cast<uint8_t>(0x80 | channelOf(o.track)), static_cast<uint8_t>(o.key), 0x40});
        }
        std::vector<uint8_t> out = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1};
        out.push_back(static_cast<uint8_t>(tracks_.size() >> 8));
        out.push_back(static_cast<uint8_t>(tracks_.size()));
        out.push_back(0);
        out.push_back(24);
        for (std::vector<MidiEvent>& events : tracks_) {
            std::stable_sort(events.begin(), events.end(), [](const MidiEvent& a, const MidiEvent& b) {
                return a.tick != b.tick ? a.tick < b.tick : a.order < b.order;
            });
            std::vector<uint8_t> body;
            long last = 0;
            for (const MidiEvent& e : events) {
                if (e.tick > end) continue;
                putVar(body, static_cast<uint32_t>(e.tick - last));
                last = e.tick;
                body.insert(body.end(), e.bytes.begin(), e.bytes.end());
            }
            putVar(body, static_cast<uint32_t>(std::max(0L, end - last)));
            body.insert(body.end(), {0xFF, 0x2F, 0x00});
            out.insert(out.end(), {'M', 'T', 'r', 'k'});
            put32(out, static_cast<uint32_t>(body.size()));
            out.insert(out.end(), body.begin(), body.end());
        }
        return out;
    }

private:
    struct Off {
        int track, key;
        long tick;
        bool tie;
    };
    void add(int track, long tick, int order, std::vector<uint8_t> bytes) {
        tracks_[static_cast<size_t>(track)].push_back({tick, order, std::move(bytes)});
    }
    std::vector<std::vector<MidiEvent>> tracks_;
    std::vector<Off> offs_;
    int bank_;
};

}  // namespace

std::vector<uint8_t> songMidi(const std::vector<uint8_t>& data, const Song& song, int bank, const std::string& title) {
    const Rom rom{data};
    const int count = std::min<int>(rom.u8(song.header), kMaxTracks);
    MidiWriter midi(count, bank);
    Sequencer seq(rom, song.header, &midi);
    midi.seq = &seq;
    midi.start();
    midi.name(0, title);
    // Its loop once: as far as the jump back of its longest track (measured again, in ticks).
    Sequencer probe(rom, song.header, nullptr);
    const long maxTicks = static_cast<long>(20 * 60 * kFrameHz) * 4;
    while (!probe.measured() && probe.ticks() < maxTicks) probe.tick();
    long from = 0, to = 0;
    const bool loops = probe.loop(&from, &to);
    const long end = loops ? to : probe.ticks();
    while (seq.ticks() < end && !seq.ended()) seq.tick();
    long last = seq.ticks();
    if (loops) {
        midi.marker(from, "loopStart");
        midi.marker(to, "loopEnd");
        last = to;
    }
    return midi.finish(last);
}

// ---------------------------------------------------------------------------------------
// The SoundFont.

namespace {

struct Sf2 {
    struct SampleHeader {
        std::string name;
        uint32_t start, end, loopStart, loopEnd, rate;
        uint8_t pitch;
        int8_t correction;
    };
    struct Gen {
        uint16_t op;
        uint16_t amount;
    };
    struct Zone {
        std::vector<Gen> gens;
    };
    struct Instrument {
        std::string name;
        std::vector<Zone> zones;
    };
    struct Preset {
        std::string name;
        int program, bank;
        int instrument;
    };
    std::vector<int16_t> pcm;
    std::vector<SampleHeader> samples;
    std::vector<Instrument> instruments;
    std::vector<Preset> presets;

    int addSample(const std::string& name, const std::vector<int16_t>& data, double rate, int rootKey, bool looped,
                  uint32_t loopStart) {
        SampleHeader h{};
        h.name = name;
        h.start = static_cast<uint32_t>(pcm.size());
        pcm.insert(pcm.end(), data.begin(), data.end());
        h.end = static_cast<uint32_t>(pcm.size());
        // A loop must be some samples long; a sample that does not loop gets one at its end.
        if (looped && data.size() - loopStart >= 2) {
            h.loopStart = h.start + loopStart;
            h.loopEnd = h.end;
        } else {
            h.loopStart = h.end > h.start + 2 ? h.end - 2 : h.start;
            h.loopEnd = h.end;
        }
        pcm.insert(pcm.end(), 46, 0);
        const double r = std::clamp(rate, 400.0, 200000.0);
        h.rate = static_cast<uint32_t>(std::lround(r));
        h.pitch = static_cast<uint8_t>(rootKey);
        h.correction = static_cast<int8_t>(std::clamp(std::lround(1200.0 * std::log2(r / h.rate)), -99L, 99L));
        samples.push_back(h);
        return static_cast<int>(samples.size()) - 1;
    }

    static void putName(std::vector<uint8_t>& out, const std::string& s) {
        char buf[20] = {};
        std::memcpy(buf, s.data(), std::min<size_t>(s.size(), 19));
        out.insert(out.end(), buf, buf + 20);
    }
    static void put16(std::vector<uint8_t>& out, uint32_t v) {
        out.push_back(static_cast<uint8_t>(v));
        out.push_back(static_cast<uint8_t>(v >> 8));
    }
    static void put32le(std::vector<uint8_t>& out, uint32_t v) {
        put16(out, v & 0xFFFF);
        put16(out, v >> 16);
    }
    static void chunk(std::vector<uint8_t>& out, const char* id, const std::vector<uint8_t>& body) {
        out.insert(out.end(), id, id + 4);
        put32le(out, static_cast<uint32_t>(body.size()));
        out.insert(out.end(), body.begin(), body.end());
        if (body.size() & 1) out.push_back(0);
    }
    static std::vector<uint8_t> list(const char* type, const std::vector<uint8_t>& body) {
        std::vector<uint8_t> out(type, type + 4);
        out.insert(out.end(), body.begin(), body.end());
        return out;
    }
    static std::vector<uint8_t> text(const std::string& s) {
        std::vector<uint8_t> b(s.begin(), s.end());
        b.push_back(0);
        if (b.size() & 1) b.push_back(0);
        return b;
    }

    std::vector<uint8_t> write(const std::string& name) {
        std::vector<uint8_t> info;
        chunk(info, "ifil", {2, 0, 1, 0});
        chunk(info, "isng", text("EMU8000"));
        chunk(info, "INAM", text(name));
        chunk(info, "ISFT", text("plumemu"));
        std::vector<uint8_t> sdta;
        {
            std::vector<uint8_t> smpl;
            smpl.reserve(pcm.size() * 2);
            for (int16_t v : pcm) put16(smpl, static_cast<uint16_t>(v));
            chunk(sdta, "smpl", smpl);
        }
        std::vector<uint8_t> phdr, pbag, pmod, pgen, inst, ibag, imod, igen, shdr;
        std::sort(presets.begin(), presets.end(), [](const Preset& a, const Preset& b) {
            return a.bank != b.bank ? a.bank < b.bank : a.program < b.program;
        });
        int bag = 0;
        for (const Preset& p : presets) {
            putName(phdr, p.name);
            put16(phdr, static_cast<uint32_t>(p.program));
            put16(phdr, static_cast<uint32_t>(p.bank));
            put16(phdr, static_cast<uint32_t>(bag));
            put32le(phdr, 0);
            put32le(phdr, 0);
            put32le(phdr, 0);
            put16(pbag, static_cast<uint32_t>(bag));  // its one zone: the instrument
            put16(pbag, 0);
            put16(pgen, 41);
            put16(pgen, static_cast<uint32_t>(p.instrument));
            ++bag;
        }
        putName(phdr, "EOP");
        phdr.insert(phdr.end(), 18, 0);
        put16(pbag, static_cast<uint32_t>(bag));
        put16(pbag, 0);
        pmod.insert(pmod.end(), 10, 0);
        pgen.insert(pgen.end(), 4, 0);
        int ibagN = 0, igenN = 0;
        for (const Instrument& in : instruments) {
            putName(inst, in.name);
            put16(inst, static_cast<uint32_t>(ibagN));
            for (const Zone& z : in.zones) {
                put16(ibag, static_cast<uint32_t>(igenN));
                put16(ibag, 0);
                for (const Gen& g : z.gens) {
                    put16(igen, g.op);
                    put16(igen, g.amount);
                    ++igenN;
                }
                ++ibagN;
            }
        }
        putName(inst, "EOI");
        put16(inst, static_cast<uint32_t>(ibagN));
        put16(ibag, static_cast<uint32_t>(igenN));
        put16(ibag, 0);
        imod.insert(imod.end(), 10, 0);
        igen.insert(igen.end(), 4, 0);
        for (const SampleHeader& h : samples) {
            putName(shdr, h.name);
            put32le(shdr, h.start);
            put32le(shdr, h.end);
            put32le(shdr, h.loopStart);
            put32le(shdr, h.loopEnd);
            put32le(shdr, h.rate);
            shdr.push_back(h.pitch);
            shdr.push_back(static_cast<uint8_t>(h.correction));
            put16(shdr, 0);
            put16(shdr, 1);  // mono
        }
        putName(shdr, "EOS");
        shdr.insert(shdr.end(), 26, 0);
        std::vector<uint8_t> pdta;
        chunk(pdta, "phdr", phdr);
        chunk(pdta, "pbag", pbag);
        chunk(pdta, "pmod", pmod);
        chunk(pdta, "pgen", pgen);
        chunk(pdta, "inst", inst);
        chunk(pdta, "ibag", ibag);
        chunk(pdta, "imod", imod);
        chunk(pdta, "igen", igen);
        chunk(pdta, "shdr", shdr);
        std::vector<uint8_t> body = {'s', 'f', 'b', 'k'};
        chunk(body, "LIST", list("INFO", info));
        chunk(body, "LIST", list("sdta", sdta));
        chunk(body, "LIST", list("pdta", pdta));
        std::vector<uint8_t> out;
        chunk(out, "RIFF", body);
        return out;
    }
};

// Seconds as SoundFont timecents.
uint16_t timecents(double seconds) {
    if (seconds <= 0.001) return static_cast<uint16_t>(static_cast<int16_t>(-12000));
    return static_cast<uint16_t>(static_cast<int16_t>(std::clamp(1200.0 * std::log2(seconds), -12000.0, 8000.0)));
}

// The time a per-frame multiplication by `factor`/256 takes to fall 100 dB.
double fallSeconds(int factor) {
    if (factor <= 0) return 0;
    if (factor >= 256) return 100;
    const double perFrame = 20.0 * std::log10(256.0 / factor);
    return 100.0 / perFrame / kFrameHz;
}

class FontBuilder {
public:
    explicit FontBuilder(const Rom& rom) : rom_(rom) {}
    Sf2 sf2;

    void addGroup(uint32_t group, int bank, const std::set<int>& programs) {
        for (int p : programs) {
            const Voice v = readVoice(rom_, group, p);
            if (v.kind == Kind::None) continue;
            Sf2::Instrument in;
            char name[20];
            std::snprintf(name, sizeof name, "%d:%d", bank, p);
            in.name = name;
            if (v.kind == Kind::Split) {
                int from = 0;
                for (int k = 1; k <= 128; ++k) {
                    if (k < 128 && rom_.u8(v.keyMap + static_cast<uint32_t>(k)) == rom_.u8(v.keyMap + static_cast<uint32_t>(from))) continue;
                    const Voice sub = readVoice(rom_, v.pointer, rom_.u8(v.keyMap + static_cast<uint32_t>(from)));
                    if (sub.kind != Kind::None && sub.kind != Kind::Split && sub.kind != Kind::Drums)
                        zone(in, sub, from, k - 1, -1);
                    from = k;
                }
            } else if (v.kind == Kind::Drums) {
                for (int k = 0; k < 128; ++k) {
                    const Voice sub = readVoice(rom_, v.pointer, k);
                    if (sub.kind == Kind::None || sub.kind == Kind::Split || sub.kind == Kind::Drums) continue;
                    // Played at its own key: the key pressed sounds as that one.
                    zone(in, sub, k, k, sub.fixed ? k : std::clamp(k + 60 - sub.key, 0, 127));
                }
            } else {
                zone(in, v, 0, 127, -1);
            }
            if (in.zones.empty()) continue;
            sf2.instruments.push_back(std::move(in));
            sf2.presets.push_back({sf2.instruments.back().name, p, bank, static_cast<int>(sf2.instruments.size()) - 1});
        }
    }

private:
    void zone(Sf2::Instrument& in, const Voice& v, int low, int high, int root) {
        Sf2::Zone z;
        z.gens.push_back({43, static_cast<uint16_t>(low | high << 8)});
        int sample = -1;
        bool looped = true;
        if (v.kind == Kind::Sample) {
            sample = sampleFor(v.pointer, &looped);
            if (v.fixed) {
                z.gens.push_back({56, 0});  // no change with the key
                if (root < 0) root = 60;
            }
        } else {
            sample = cgbSample(v);
        }
        if (sample < 0) return;
        if (root >= 0) z.gens.push_back({58, static_cast<uint16_t>(root)});
        if (v.pan & 0x80) z.gens.push_back({17, static_cast<uint16_t>(static_cast<int16_t>((static_cast<int>(v.pan) - 0xC0) * 500 / 64))});
        if (v.kind == Kind::Sample) {
            const double attack = v.attack >= 255 ? 0 : (v.attack ? 255.0 / v.attack : 255.0) / kFrameHz;
            z.gens.push_back({34, timecents(attack)});
            z.gens.push_back({36, timecents(fallSeconds(v.decay))});
            const double s = v.sustain;
            z.gens.push_back({37, static_cast<uint16_t>(s <= 0 ? 1440 : std::min(1440.0, 200.0 * std::log10(255.0 / s)))});
            z.gens.push_back({38, timecents(fallSeconds(v.release))});
        } else {
            // The Game Boy's envelopes: a step of 1/15 every so many frames.
            const int a = v.attack & 7, d = v.decay & 7, s = v.sustain & 15, r = v.release & 7;
            z.gens.push_back({34, timecents(a * 15.0 / kFrameHz)});
            z.gens.push_back({36, timecents(d * 15.0 / kFrameHz)});
            z.gens.push_back({37, static_cast<uint16_t>(s == 0 ? 1440 : std::min(1440.0, 200.0 * std::log10(15.0 / s)))});
            z.gens.push_back({38, timecents(r * 15.0 / kFrameHz)});
        }
        z.gens.push_back({54, static_cast<uint16_t>(looped ? 1 : 0)});
        z.gens.push_back({53, static_cast<uint16_t>(sample)});
        in.zones.push_back(std::move(z));
    }
    int sampleFor(uint32_t at, bool* looped) {
        const Sample& s = sampleAt(rom_, at, cache_);
        *looped = s.looped;
        const auto it = samples_.find(at);
        if (it != samples_.end()) return it->second;
        std::vector<int16_t> pcm(s.pcm.size());
        for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = static_cast<int16_t>(s.pcm[i] * 256);
        if (pcm.empty()) pcm.assign(8, 0);
        char name[20];
        std::snprintf(name, sizeof name, "%08X", at);
        const int index = sf2.addSample(name, pcm, s.rate, 60, s.looped, s.loopStart);
        samples_[at] = index;
        return index;
    }
    int cgbSample(const Voice& v) {
        // A square of each duty, a wave of each of the game's, noise: one cycle (or a
        // second of noise) at a rate that makes key 69 an A of 440 Hz.
        const uint32_t id = v.kind == Kind::Square ? v.duty : v.kind == Kind::Noise ? 4u + v.duty : v.pointer;
        const auto it = cgb_.find(id);
        if (it != cgb_.end()) return it->second;
        std::vector<int16_t> pcm;
        int index;
        if (v.kind == Kind::Noise) {
            uint32_t lfsr = 0x7FFF;
            for (int i = 0; i < 22050; ++i) {
                const uint32_t bit = (lfsr ^ (lfsr >> 1)) & 1;
                lfsr = (lfsr >> 1) | (bit << 14);
                if (v.duty) lfsr = (lfsr & ~0x40u) | (bit << 6);
                pcm.push_back(static_cast<int16_t>((lfsr & 1) ? -9000 : 9000));
            }
            index = sf2.addSample(v.duty ? "noise7" : "noise15", pcm, 22050, 60, true, 0);
        } else {
            static const int kHigh[4] = {4, 8, 16, 24};  // of 32: 12.5, 25, 50, 75 %
            for (int i = 0; i < 32; ++i) {
                int value;
                if (v.kind == Kind::Square) {
                    value = i < kHigh[v.duty & 3] ? 9000 : -9000;
                } else {
                    const uint8_t b = rom_.u8(v.pointer + static_cast<uint32_t>(i / 2));
                    const int nibble = (i & 1) ? b & 15 : b >> 4;
                    value = static_cast<int>((nibble - 7.5) / 7.5 * 9000);
                }
                pcm.push_back(static_cast<int16_t>(value));
            }
            index = sf2.addSample(v.kind == Kind::Square ? "square" : "wave", pcm, 440.0 * 32, 69, true, 0);
        }
        cgb_[id] = index;
        return index;
    }

    const Rom& rom_;
    std::map<uint32_t, Sample> cache_;
    std::map<uint32_t, int> samples_;
    std::map<uint32_t, int> cgb_;
};

}  // namespace

std::vector<uint32_t> voiceGroups(const std::vector<Song>& songs) {
    std::vector<uint32_t> groups;
    for (const Song& s : songs)
        if (std::find(groups.begin(), groups.end(), s.voiceGroup) == groups.end()) groups.push_back(s.voiceGroup);
    return groups;
}

namespace {

// The instruments a song plays: its tracks' voices when they play a note.
class ProgramsUsed : public Listener {
public:
    Sequencer* seq = nullptr;
    std::set<int>* programs = nullptr;
    void note(int track, int, int, int) override { programs->insert(seq->tracks()[static_cast<size_t>(track)].voice & 127); }
    void endTie(int, int) override {}
};

}  // namespace

std::vector<uint8_t> soundFont(const std::vector<uint8_t>& data, const std::vector<Song>& songs, const std::string& name) {
    const Rom rom{data};
    const std::vector<uint32_t> groups = voiceGroups(songs);
    std::vector<std::set<int>> programs(groups.size());
    for (const Song& s : songs) {
        const size_t g = static_cast<size_t>(std::find(groups.begin(), groups.end(), s.voiceGroup) - groups.begin());
        ProgramsUsed used;
        Sequencer seq(rom, s.header, &used);
        used.seq = &seq;
        used.programs = &programs[g];
        const long maxTicks = static_cast<long>(20 * 60 * kFrameHz) * 4;
        while (!seq.measured() && seq.ticks() < maxTicks) seq.tick();
    }
    FontBuilder builder(rom);
    for (size_t i = 0; i < groups.size(); ++i) builder.addGroup(groups[i], static_cast<int>(std::min<size_t>(i, 127)), programs[i]);
    return builder.sf2.write(name);
}

// ---------------------------------------------------------------------------------------
// The player.

namespace {

constexpr int kSampleVoices = 12;

class Player : public Listener {
public:
    Player(const Rom& rom, uint32_t header, int rate) : rom_(rom), seq_(rom, header, this), rate_(rate) {
        group_ = rom.u32(header + 4);
        lfo_.resize(seq_.tracks().size());
    }
    Sequencer& sequencer() { return seq_; }
    bool silent() const {
        for (const Channel& c : channels_)
            if (c.active) return false;
        return true;
    }

    // A frame of the driver: its ticks, the envelopes, and its sound into `out` (stereo).
    void frame(std::vector<float>& out) {
        clock_.frame(seq_, [this] { tick(); });
        for (Channel& c : channels_)
            if (c.active) envelope(c);
        samplesDue_ += rate_ / kFrameHz;
        const int n = static_cast<int>(samplesDue_);
        samplesDue_ -= n;
        const size_t at = out.size();
        out.resize(at + 2 * static_cast<size_t>(n), 0.0f);
        for (Channel& c : channels_)
            if (c.active) mix(c, out.data() + at, n);
    }

    void note(int track, int key, int velocity, int ticks) override {
        const Track& t = seq_.tracks()[static_cast<size_t>(track)];
        const Voice v = readVoice(rom_, group_, t.voice);
        int playKey = key;
        const Voice sound = resolve(rom_, v, &playKey);
        if (sound.kind == Kind::None) return;
        Channel* c = nullptr;
        if (sound.kind == Kind::Sample) {
            // A free one, else the quietest that is letting go, else the oldest.
            for (Channel& ch : channels_)
                if (!ch.active && !ch.cgb) {
                    c = &ch;
                    break;
                }
            if (!c) {
                for (Channel& ch : channels_)
                    if (!ch.cgb && (!c || (ch.released && !c->released) || (ch.released == c->released && ch.age < c->age)))
                        c = &ch;
            }
        } else {
            // The Game Boy's channels: one each.
            const int slot = sound.kind == Kind::Square ? ((sound.type & 7) == 1 ? 0 : 1) : sound.kind == Kind::Wave ? 2 : 3;
            c = &channels_[kSampleVoices + slot];
        }
        *c = Channel{};
        c->active = true;
        c->cgb = sound.kind != Kind::Sample;
        c->track = track;
        c->key = key;
        c->playKey = playKey;
        c->velocity = velocity;
        c->gate = ticks;
        c->voice = sound;
        c->age = ++age_;
        c->pan = (sound.pan & 0x80) ? static_cast<int>(sound.pan) - 0xC0 : -1000;
        if (sound.kind == Kind::Sample) c->sample = &sampleAt(rom_, sound.pointer, samples_);
        if (sound.kind == Kind::Noise) c->lfsr = 0x7FFF;
        if (c->cgb) {
            c->env = (sound.attack & 7) ? 0 : 15;
            c->stage = (sound.attack & 7) ? 0 : 1;
        } else {
            c->env = sound.attack >= 255 ? 255 : 0;
            c->stage = sound.attack >= 255 ? 1 : 0;
        }
        Lfo& l = lfo_[static_cast<size_t>(track)];
        l.delay = t.lfoDelay;
        l.phase = 0;
        l.value = 0;
    }
    void endTie(int track, int key) override {
        for (Channel& c : channels_)
            if (c.active && c.track == track && c.gate < 0 && c.key == key && !c.released) {
                c.released = true;
                c.stage = 3;
            }
    }

private:
    struct Lfo {
        int delay = 0, phase = 0, value = 0;  // value: -127..127
    };
    struct Channel {
        bool active = false, cgb = false, released = false;
        int track = 0, key = 60, playKey = 60, velocity = 127, gate = 0, pan = -1000;
        Voice voice;
        const Sample* sample = nullptr;
        double pos = 0;
        int env = 0, stage = 0, envCount = 0;  // stage: attack, decay, sustain, release
        uint32_t age = 0, lfsr = 0x7FFF;
    };

    void tick() {
        for (Channel& c : channels_)
            if (c.active && !c.released && c.gate > 0 && --c.gate == 0) {
                c.released = true;
                c.stage = 3;
            }
        seq_.tick();
        for (size_t i = 0; i < lfo_.size(); ++i) {
            const Track& t = seq_.tracks()[i];
            Lfo& l = lfo_[i];
            if (t.mod == 0) {
                l.value = 0;
                continue;
            }
            if (l.delay > 0) {
                --l.delay;
                continue;
            }
            l.phase = (l.phase + t.lfoSpeed) & 255;
            const int tri = l.phase < 64 ? l.phase : l.phase < 192 ? 128 - l.phase : l.phase - 256;
            l.value = tri * t.mod / 64;
        }
    }

    void envelope(Channel& c) {
        if (c.cgb) {
            const int a = c.voice.attack & 7, d = c.voice.decay & 7, s = c.voice.sustain & 15, r = c.voice.release & 7;
            auto every = [&c](int frames) {
                if (++c.envCount < frames) return false;
                c.envCount = 0;
                return true;
            };
            switch (c.stage) {
            case 0:
                if (every(a) && ++c.env >= 15) c.stage = 1;
                break;
            case 1:
                if (d == 0) {
                    c.env = s;
                    c.stage = 2;
                } else if (every(d)) {
                    if (c.env > s) --c.env;
                    if (c.env <= s) c.stage = 2;
                }
                break;
            case 2: break;
            default:
                if (r == 0 || (every(r) && --c.env <= 0)) c.active = false;
                break;
            }
            if (c.stage == 2 && s == 0) c.active = false;
            return;
        }
        switch (c.stage) {
        case 0:
            c.env += c.voice.attack;
            if (c.env >= 255) {
                c.env = 255;
                c.stage = 1;
            }
            break;
        case 1:
            c.env = c.env * c.voice.decay / 256;
            if (c.env <= c.voice.sustain) {
                c.env = c.voice.sustain;
                c.stage = 2;
                if (c.env == 0) c.active = false;
            }
            break;
        case 2: break;
        default:
            c.env = c.env * c.voice.release / 256;
            if (c.env <= 0) c.active = false;
            break;
        }
    }

    void mix(Channel& c, float* out, int n) {
        const Track& t = seq_.tracks()[static_cast<size_t>(c.track)];
        const Lfo& l = lfo_[static_cast<size_t>(c.track)];
        double semis = t.bend * t.bendRange / 64.0 + t.tune / 64.0;
        double gain = t.volume / 127.0 * c.velocity / 127.0;
        int pan = c.pan != -1000 ? c.pan : t.pan;
        if (t.modType == 0) semis += l.value / 16.0;
        else if (t.modType == 1) gain *= std::clamp(1.0 + l.value / 128.0, 0.0, 2.0);
        else pan += l.value / 2;
        pan = std::clamp(pan, -64, 63);
        const double left = (64 - pan) / 64.0, right = (64 + pan) / 64.0;
        if (c.cgb) {
            gain *= c.env / 15.0 * 0.35;
        } else {
            gain *= c.env / 255.0 * 0.5;
        }
        const float gl = static_cast<float>(std::min(1.0, left) * gain), gr = static_cast<float>(std::min(1.0, right) * gain);
        const double note = c.playKey + semis;
        switch (c.voice.kind) {
        case Kind::Sample: {
            const Sample& s = *c.sample;
            if (s.pcm.empty()) {
                c.active = false;
                return;
            }
            const double hz = c.voice.fixed ? s.rate : s.rate * std::pow(2.0, (note - 60) / 12.0);
            const double step = hz / rate_;
            const double size = static_cast<double>(s.pcm.size());
            for (int i = 0; i < n; ++i) {
                if (c.pos >= size) {
                    if (!s.looped) {
                        c.active = false;
                        return;
                    }
                    c.pos -= size - s.loopStart;
                }
                const size_t p = static_cast<size_t>(c.pos);
                const double f = c.pos - static_cast<double>(p);
                const size_t q = p + 1 < s.pcm.size() ? p + 1 : (s.looped ? s.loopStart : p);
                const float v = static_cast<float>((s.pcm[p] * (1 - f) + s.pcm[q] * f) / 128.0);
                out[2 * i] += v * gl;
                out[2 * i + 1] += v * gr;
                c.pos += step;
            }
            break;
        }
        case Kind::Square:
        case Kind::Wave: {
            static const int kHigh[4] = {4, 8, 16, 24};
            const double hz = 440.0 * std::pow(2.0, (note - 69) / 12.0);
            const double step = hz * 32 / rate_;
            for (int i = 0; i < n; ++i) {
                const int k = static_cast<int>(c.pos) & 31;
                float v;
                if (c.voice.kind == Kind::Square) {
                    v = k < kHigh[c.voice.duty & 3] ? 1.0f : -1.0f;
                } else {
                    const uint8_t b = rom_.u8(c.voice.pointer + static_cast<uint32_t>(k / 2));
                    v = static_cast<float>((((k & 1) ? b & 15 : b >> 4) - 7.5) / 7.5);
                }
                out[2 * i] += v * gl;
                out[2 * i + 1] += v * gr;
                c.pos += step;
                if (c.pos >= 32) c.pos -= 32;
            }
            break;
        }
        case Kind::Noise: {
            const double hz = std::clamp(4096.0 * std::pow(2.0, (note - 60) / 12.0), 2.0, 524288.0);
            const double step = hz / rate_;
            for (int i = 0; i < n; ++i) {
                c.pos += step;
                while (c.pos >= 1) {
                    c.pos -= 1;
                    const uint32_t bit = (c.lfsr ^ (c.lfsr >> 1)) & 1;
                    c.lfsr = (c.lfsr >> 1) | (bit << 14);
                    if (c.voice.duty) c.lfsr = (c.lfsr & ~0x40u) | (bit << 6);
                }
                const float v = (c.lfsr & 1) ? -1.0f : 1.0f;
                out[2 * i] += v * gl * 0.6f;
                out[2 * i + 1] += v * gr * 0.6f;
            }
            break;
        }
        default: c.active = false; break;
        }
    }

    const Rom& rom_;
    Sequencer seq_;
    Clock clock_;
    double rate_;
    double samplesDue_ = 0;
    uint32_t group_ = 0, age_ = 0;
    Channel channels_[kSampleVoices + 4];
    std::vector<Lfo> lfo_;
    std::map<uint32_t, Sample> samples_;
};

// Plays the song for `seconds` (fading over the last `fade`), handing each frame's sound
// to `sink`. False if cancelled.
template <class Sink>
bool play(const Rom& rom, const Song& song, const Render& how, double seconds, double fade, const std::atomic<bool>* cancel,
          Sink&& sink) {
    Player player(rom, song.header, how.rate);
    std::vector<float> buffer;
    const long total = static_cast<long>(seconds * how.rate);
    const long fadeFrom = total - static_cast<long>(fade * how.rate);
    long done = 0;
    int frames = 0;
    while (done < total) {
        if (cancel && (++frames & 63) == 0 && *cancel) return false;
        buffer.clear();
        player.frame(buffer);
        const long n = std::min(static_cast<long>(buffer.size() / 2), total - done);
        for (long i = 0; i < n; ++i) {
            const long at = done + i;
            const float g = fade > 0 && at > fadeFrom ? static_cast<float>(total - at) / static_cast<float>(total - fadeFrom) : 1.0f;
            buffer[static_cast<size_t>(2 * i)] *= g;
            buffer[static_cast<size_t>(2 * i + 1)] *= g;
        }
        sink(buffer.data(), n);
        done += n;
        // A song that ends ends when its last note has died away.
        if (song.loopSeconds <= 0 && player.sequencer().ended() && player.silent()) break;
    }
    return true;
}

}  // namespace

bool renderSong(const std::vector<uint8_t>& data, const Song& song, const Render& how, std::vector<int16_t>* out,
                const std::atomic<bool>* cancel) {
    const Rom rom{data};
    out->clear();
    double seconds, fade = 0;
    if (song.loopSeconds > 0) {
        seconds = song.loopStart + how.loops * song.loopSeconds + how.fadeSeconds;
        fade = how.fadeSeconds;
    } else {
        seconds = song.seconds + 3;
    }
    seconds = std::min(seconds, how.maxSeconds);
    fade = std::min(fade, seconds / 2);
    // Once to find how loud it gets, again at the level that makes its peak just under full.
    float peak = 0;
    if (!play(rom, song, how, seconds, fade, cancel, [&](const float* s, long n) {
            for (long i = 0; i < 2 * n; ++i) peak = std::max(peak, std::fabs(s[i]));
        }))
        return false;
    const float gain = peak > 0 ? 0.89f / peak : 1.0f;
    out->reserve(static_cast<size_t>(seconds * how.rate * 2));
    return play(rom, song, how, seconds, fade, cancel, [&](const float* s, long n) {
        for (long i = 0; i < 2 * n; ++i)
            out->push_back(static_cast<int16_t>(std::clamp(s[i] * gain * 32767.0f, -32768.0f, 32767.0f)));
    });
}

}  // namespace plumnin::m4a
