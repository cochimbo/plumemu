#include "songs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>

#include "core/i18n.h"
#include "pc_engine.h"
#include "vgm.h"

namespace plumpce {

namespace {

constexpr double kMasterHz = PcEngine::kMasterHz;
constexpr int kRam = PcEngine::kRamSize;
constexpr int kSilent = 300;     // the loudest sample of a frame that still counts as quiet
constexpr double kMinLoop = 4;   // seconds: a shorter repeat is not the song's loop
constexpr int kMaxCandidates = 48;

bool stackByte(int i) { return i >= 0x100 && i < 0x200; }

// Finds where a song starts again: the RAM, each time the sound program's interrupt comes
// (its tick), the same as at an earlier tick, and the same again tick after tick for as
// long as the song had played between them (up to half a minute). The first ticks also
// learn which bytes do not count (they change at nearly every one): those are left out.
class LoopFinder {
public:
    struct Loop {
        uint64_t start = 0, end = 0;  // master clocks
    };
    void tick(const uint8_t* ram, uint64_t clock) {
        if (learned_ < kLearnTicks) {
            if (!learning_.empty())
                for (int i = 0; i < kRam; ++i) changes_[i] += learning_.back().ram[static_cast<size_t>(i)] != ram[i];
            learning_.push_back({std::vector<uint8_t>(ram, ram + kRam), clock});
            if (++learned_ == kLearnTicks) {
                for (int i = 0; i < kRam; ++i) skip_[i] = stackByte(i) || changes_[i] >= (kLearnTicks - 1) * 9 / 10;
                // The ticks it learned from count too: a song may loop back to its start.
                for (const Snapshot& s : learning_) ticks_.push_back({hash(s.ram.data()), s.clock});
                learning_.clear();
            }
            return;
        }
        ticks_.push_back({hash(ram), clock});
    }
    bool look(Loop* loop) {
        for (; hashed_ < ticks_.size(); ++hashed_) {
            const auto it = first_.find(ticks_[hashed_].hash);
            if (it == first_.end()) {
                first_.emplace(ticks_[hashed_].hash, hashed_);
                continue;
            }
            const double period = static_cast<double>(ticks_[hashed_].clock - ticks_[it->second].clock) / kMasterHz;
            if (period >= kMinLoop) pending_.push_back({it->second, hashed_});
        }
        const uint64_t now = ticks_.empty() ? 0 : ticks_.back().clock;
        for (size_t i = 0; i < pending_.size();) {
            const auto [p, q] = pending_[i];
            const uint64_t span = std::min<uint64_t>(ticks_[q].clock - ticks_[p].clock, static_cast<uint64_t>(30 * kMasterHz));
            if (now < ticks_[q].clock + span) {
                ++i;
                continue;
            }
            bool same = true;
            for (size_t m = 0; same && q + m < ticks_.size() && ticks_[q + m].clock - ticks_[q].clock <= span; ++m)
                same = ticks_[p + m].hash == ticks_[q + m].hash;
            if (same) {
                *loop = {ticks_[p].clock, ticks_[q].clock};
                return true;
            }
            pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(i));
        }
        return false;
    }

private:
    struct Tick {
        uint64_t hash, clock;
    };
    struct Snapshot {
        std::vector<uint8_t> ram;
        uint64_t clock;
    };
    uint64_t hash(const uint8_t* ram) const {
        uint64_t h = 1469598103934665603ull;
        for (int i = 0; i < kRam; ++i) h = (h ^ (skip_[i] ? 0 : ram[i])) * 1099511628211ull;
        return h;
    }
    static constexpr int kLearnTicks = 120;
    int learned_ = 0;
    std::vector<Snapshot> learning_;
    int changes_[kRam] = {};
    bool skip_[kRam] = {};
    std::vector<Tick> ticks_;
    size_t hashed_ = 0;
    std::unordered_map<uint64_t, size_t> first_;
    std::vector<std::pair<size_t, size_t>> pending_;
};

// What the game's main program does, watched: the routines it calls (with what in its
// registers) and the bytes it writes, and which interrupt writes the PSG.
class Watcher : public HuC6280Tracer {
public:
    struct Call {
        uint16_t logical = 0;
        uint8_t mpr[8] = {};
        int count = 0, firstFrame = -1;
        std::set<uint8_t> values[3];  // A, X, Y
    };
    struct Byte {
        int writes = 0, firstFrame = -1;
        std::set<uint8_t> values;
        bool readInInterrupt = false;
    };
    explicit Watcher(PcEngine& pce) : pce_(pce) {}
    int frame = 0;
    bool watching = true;
    std::map<uint32_t, Call> calls;  // by physical address
    std::vector<Byte> bytes = std::vector<Byte>(kRam);
    std::map<uint16_t, int> psgByVector;
    std::function<void(uint16_t)> onInterrupt;


    void call(uint16_t to, uint8_t a, uint8_t x, uint8_t y) override {
        if (!watching || !vectors_.empty()) return;
        Call& c = calls[pce_.cpu().physical(to)];
        if (c.count++ == 0) {
            c.logical = to;
            std::memcpy(c.mpr, pce_.cpu().state().mpr, sizeof c.mpr);
            c.firstFrame = frame;
        }
        const uint8_t r[3] = {a, x, y};
        for (int i = 0; i < 3; ++i)
            if (c.values[i].size() < 64) c.values[i].insert(r[i]);
    }
    void interrupt(uint16_t vector) override {
        vectors_.push_back(vector);
        if (onInterrupt) onInterrupt(vector);
    }
    void returned() override {
        if (!vectors_.empty()) vectors_.pop_back();
    }
    void ram(uint16_t i, uint8_t value, bool write) {
        if (!watching || stackByte(i)) return;
        Byte& b = bytes[i];
        if (vectors_.empty()) {
            if (write) {
                if (b.writes++ == 0) b.firstFrame = frame;
                if (b.values.size() < 64) b.values.insert(value);
            }
        } else if (!write) {
            b.readInInterrupt = true;
        }
    }
    void psg() {
        if (watching && !vectors_.empty()) ++psgByVector[vectors_.back()];
    }
    void reset() { vectors_.clear(); }

private:
    PcEngine& pce_;
    std::vector<uint16_t> vectors_;
};

// A moment of the game: its savestate, and how deep in interrupts the processor was.
struct Moment {
    std::vector<uint8_t> state;
    int depth = 0;
};

// A way of asking for a song.
struct Way {
    bool routine = false;
    uint32_t id = 0;  // the routine's physical address, or the byte's offset in RAM
    int reg = 0;      // 0-2: A, X, Y
    Watcher::Call call;
    Moment from;  // when it is asked
    int score = 0;
    std::string text() const {
        char s[64];
        if (routine) std::snprintf(s, sizeof s, "rutina %06X (%c)", id, "AXY"[reg]);
        else std::snprintf(s, sizeof s, "byte %04X", 0x2000 + id);
        return s;
    }
};

int framePeak(const PcEngine& pce) {
    int peak = 0;
    for (int16_t s : pce.audioSamples()) peak = std::max(peak, std::abs(static_cast<int>(s)));
    return peak;
}

class Ripper {
public:
    using Options = SongRipper::Options;
    using Progress = SongRipper::Progress;
    Ripper(const Options& o, Progress* p) : options_(o), progress_(p) {}

    bool load(const std::vector<uint8_t>& rom, std::string* error) {
        pce_ = std::make_unique<PcEngine>();
        if (!pce_->loadRom(rom, error)) return false;
        pce_->setSampleRate(44100);
        pce_->setDrawing(false);
        watcher_ = std::make_unique<Watcher>(*pce_);
        pce_->cpu().setTracer(watcher_.get());
        pce_->onRam = [this](uint16_t i, uint8_t v, bool w) { watcher_->ram(i, v, w); };
        pce_->onPsgWrite = [this](uint8_t reg, uint8_t value, uint64_t clock) {
            watcher_->psg();
            if (recording_) record(reg, value, clock);
        };
        return true;
    }

    bool cancelled() const { return progress_ && progress_->cancel; }

    // The game runs, watched, a state kept each second.
    void watch() {
        const double fps = pce_->refreshRate();
        const int frames = static_cast<int>(options_.watchSeconds * fps);
        for (int f = 0; f < frames && !cancelled(); ++f) {
            if (f % 60 == 0) {
                states_.emplace_back();
                pce_->saveState(states_.back().state);
                states_.back().depth = pce_->cpu().interruptDepth();
            }
            watcher_->frame = f;
            plum::PadState pad{};
            pad.start = f >= 240 && f % 300 < 6;  // Run now and then, past the title
            pce_->setPads(pad, plum::PadState{});
            pce_->runFrame();
            pce_->clearAudio();
        }
        watcher_->watching = false;
        int best = 0;
        for (const auto& [vector, n] : watcher_->psgByVector)
            if (n > best) {
                best = n;
                tickVector_ = vector;
            }
    }

    // The ways the game may ask for a song, each tried.
    std::vector<Way> candidates() {
        std::vector<Way> ways;
        const int frames = watcher_->frame + 1;
        for (const auto& [id, c] : watcher_->calls) {
            if (c.count > 64 || c.count > frames / 4) continue;
            int reg = 0;
            for (int r = 1; r < 3; ++r)
                if (c.values[r].size() > c.values[reg].size()) reg = r;
            Way w;
            w.routine = true;
            w.id = id;
            w.reg = reg;
            w.call = c;
            ways.push_back(std::move(w));
        }
        for (int i = 0; i < kRam; ++i) {
            const Watcher::Byte& b = watcher_->bytes[static_cast<size_t>(i)];
            if (!b.writes || b.writes > 64 || !b.readInInterrupt) continue;
            if (b.values.size() == 1 && *b.values.begin() == 0) continue;
            Way w;
            w.id = static_cast<uint32_t>(i);
            w.call.firstFrame = b.firstFrame;
            w.call.count = b.writes;
            w.call.values[0] = b.values;
            ways.push_back(std::move(w));
        }
        // The rarest first: a game asks for its songs seldom.
        std::stable_sort(ways.begin(), ways.end(), [](const Way& a, const Way& b) { return a.call.count < b.call.count; });
        if (ways.size() > kMaxCandidates) ways.resize(kMaxCandidates);
        return ways;
    }

    // Tries a way: from a moment before the game first used it, with a few numbers. Its
    // score is how many different sounds they make.
    void tryWay(Way& w, bool alone) {
        const double fps = pce_->refreshRate();
        const size_t second = static_cast<size_t>(std::max(0, w.call.firstFrame) / 60);
        std::set<uint8_t> values(w.call.values[w.reg].begin(), w.call.values[w.reg].end());
        while (values.size() > 4) values.erase(std::prev(values.end()));
        for (uint8_t v : {1, 2, 3, 4}) values.insert(v);
        for (size_t s : {second, second + 1}) {
            if (s >= states_.size()) continue;
            std::set<uint64_t> sounds;
            for (uint8_t v : values) {
                if (cancelled()) return;
                uint64_t sig = 0;
                if (probe(w, states_[s], v, alone, static_cast<int>(2 * fps), &sig)) sounds.insert(sig);
            }
            if (static_cast<int>(sounds.size()) > w.score) {
                w.score = static_cast<int>(sounds.size());
                w.from = states_[s];
            }
        }
    }

    // Asks with `value` and listens: whether it sounded, and what it began with.
    bool probe(const Way& w, const Moment& from, uint8_t value, bool alone, int frames, uint64_t* sig) {
        if (!start(w, from, value, alone)) return false;
        int sounded = 0;
        for (int f = 0; f < frames; ++f) {
            pce_->runFrame();
            if (framePeak(*pce_) >= kSilent) ++sounded;
            pce_->clearAudio();
        }
        recording_ = false;
        *sig = signature(rec_.events().size());
        return sounded >= frames / 3;
    }

    // From `from`, with only the interrupts running (`alone`), asks for `value`, recording.
    bool start(const Way& w, const Moment& from, uint8_t value, bool alone) {
        std::string why;
        if (!pce_->loadState(from.state, &why)) return false;
        pce_->cpu().setInterruptDepth(from.depth);
        watcher_->reset();
        pce_->cpu().setInterruptsOnly(false);
        pce_->setPads(plum::PadState{}, plum::PadState{});
        rec_.begin(pce_->psg(), pce_->soundClock());
        recording_ = true;
        channels_ = 0;
        select_ = pce_->psg().state().select;
        if (w.routine) callAlone(w, value);
        else pce_->ram()[w.id] = value;
        pce_->cpu().setInterruptsOnly(alone);
        return true;
    }

    // Calls the routine with `value` in its register and the banks it had, until it
    // returns (or a while passes).
    void callAlone(const Way& w, uint8_t value) {
        HuC6280& cpu = pce_->cpu();
        HuC6280::State saved = cpu.state();
        HuC6280::State& st = cpu.state();
        std::memcpy(st.mpr, w.call.mpr, sizeof st.mpr);
        (w.reg == 0 ? st.a : w.reg == 1 ? st.x : st.y) = value;
        const uint8_t s0 = st.s;
        const int depth = cpu.interruptDepth();
        cpu.write(static_cast<uint16_t>(0x2100 | st.s--), 0xFF);  // back to 0000
        cpu.write(static_cast<uint16_t>(0x2100 | st.s--), 0xFF);
        st.pc = w.call.logical;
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

    void record(uint8_t reg, uint8_t value, uint64_t clock) {
        rec_.write(reg, value, clock);
        if (reg == 0) select_ = value & 7;
        if (reg == 4 && (value & 0x80) && (value & 0x1F) && select_ < 6) channels_ |= 1 << select_;
    }

    uint64_t signature(size_t upTo) const {
        uint64_t sig = 1469598103934665603ull;
        size_t counted = 0;
        for (size_t k = begun(); k < upTo && counted < 400; ++k, ++counted) {
            const VgmRecorder::Event& e = rec_.events()[k];
            sig = (sig ^ (static_cast<uint64_t>(e.reg) << 8 | e.value)) * 1099511628211ull;
        }
        return sig;
    }
    // The events of begin() itself (the PSG as it was) are not the song.
    size_t begun() const { return std::min<size_t>(rec_.events().size(), 3 + Psg::kChannels * 41 + 1); }

    // Every number, the way found: the songs.
    void rip(const Way& w, bool alone, const std::string& game, std::vector<SongRipper::Song>* songs, std::string* log) {
        const double fps = pce_->refreshRate();
        const int probeFrames = static_cast<int>(options_.probeSeconds * fps);
        const int maxFrames = static_cast<int>(options_.maxSeconds * fps);
        const int quietEnd = static_cast<int>(3 * fps);
        std::set<uint64_t> heard;
        char line[160];
        if (progress_) progress_->steps = 256;
        for (int number = 0; number < 256 && !cancelled(); ++number) {
            if (progress_) progress_->step = number;
            if (!start(w, w.from, static_cast<uint8_t>(number), alone)) break;
            const uint64_t from = rec_.startClock();
            LoopFinder finder;
            LoopFinder::Loop loop;
            watcher_->onInterrupt = [&](uint16_t vector) {
                if (vector == tickVector_) finder.tick(pce_->ram(), pce_->soundClock());
            };
            bool looped = false;
            int soundFrom = -1, soundTo = -1;
            for (int frame = 0; frame < maxFrames && !cancelled(); ++frame) {
                pce_->runFrame();
                if (framePeak(*pce_) >= kSilent) {
                    if (soundFrom < 0) soundFrom = frame;
                    soundTo = frame;
                }
                pce_->clearAudio();
                if (soundFrom < 0 && frame >= probeFrames) break;
                if (soundTo >= 0 && frame - soundTo >= quietEnd) break;
                if (frame % 30 == 29 && finder.look(&loop)) {
                    looped = true;
                    break;
                }
            }
            watcher_->onInterrupt = nullptr;
            recording_ = false;
            if (cancelled()) break;
            if (soundFrom < 0) continue;
            const double sounded = (soundTo - soundFrom + 1) / fps;
            const double loopSeconds = looped ? static_cast<double>(loop.end - loop.start) / kMasterHz : 0;
            int voices = 0;
            for (int c = 0; c < Psg::kChannels; ++c) voices += (channels_ >> c) & 1;
            if ((looped ? loopSeconds < options_.minSeconds && sounded < options_.minSeconds : sounded < options_.minSeconds) ||
                voices < 2) {
                std::snprintf(line, sizeof line, "%02X: un sonido de %.1f s en %d canales\n", number, sounded, voices);
                *log += line;
                continue;
            }
            const uint64_t end = looped ? loop.end
                                        : std::min(from + static_cast<uint64_t>((soundTo + 1 + fps / 2) / fps * kMasterHz),
                                                   pce_->soundClock());
            size_t upTo = 0;
            while (upTo < rec_.events().size() && rec_.events()[upTo].clock < end) ++upTo;
            if (!heard.insert(signature(upTo)).second) {
                std::snprintf(line, sizeof line, "%02X: la misma canción que otro número\n", number);
                *log += line;
                continue;
            }
            SongRipper::Song song;
            song.number = number;
            song.seconds = static_cast<double>(end - from) / kMasterHz;
            song.loopSeconds = loopSeconds;
            VgmRecorder::Tag tag;
            tag.title = plum::trf("Canción %02d", static_cast<int>(songs->size() + 1));
            tag.game = game;
            tag.notes = w.text() + " " + std::to_string(number);
            song.vgz = rec_.finish(tag, end, looped ? loop.start : 0);
            if (looped)
                std::snprintf(line, sizeof line, "%02X: canción de %.1f s, vuelve a empezar a los %.1f s\n", number, song.seconds,
                              static_cast<double>(loop.start - from) / kMasterHz);
            else
                std::snprintf(line, sizeof line, "%02X: canción de %.1f s, sin bucle\n", number, song.seconds);
            *log += line;
            songs->push_back(std::move(song));
            if (progress_) progress_->found = static_cast<int>(songs->size());
        }
    }

private:
    const Options& options_;
    Progress* progress_;
    std::unique_ptr<PcEngine> pce_;
    std::unique_ptr<Watcher> watcher_;
    std::vector<Moment> states_;
    uint16_t tickVector_ = 0;
    VgmRecorder rec_;
    bool recording_ = false;
    int channels_ = 0, select_ = 0;
};

}  // namespace

bool SongRipper::run(const std::vector<uint8_t>& rom, const Options& options, Progress* progress, std::vector<Song>* songs,
                     std::string* error, std::string* report) {
    songs->clear();
    Ripper r(options, progress);
    if (!r.load(rom, error)) return false;
    std::string log;
    r.watch();
    std::vector<Way> ways = r.candidates();
    char line[160];
    std::snprintf(line, sizeof line, "%zu formas de pedir canciones que probar\n", ways.size());
    log += line;
    // With only the interrupts running first (the game's own requests out of the way);
    // if nothing sounds so, with the whole game.
    for (bool alone : {true, false}) {
        for (Way& w : ways) {
            if (r.cancelled()) break;
            w.score = 0;
            r.tryWay(w, alone);
        }
        const auto best = std::max_element(ways.begin(), ways.end(), [](const Way& a, const Way& b) { return a.score < b.score; });
        if (best == ways.end() || best->score < 2) continue;
        std::snprintf(line, sizeof line, "se piden con %s%s (%d sonidos distintos)\n", best->text().c_str(),
                      alone ? "" : ", con el juego corriendo", best->score);
        log += line;
        r.rip(*best, alone, options.game, songs, &log);
        break;
    }
    if (progress) progress->step = progress->steps.load();
    if (report) *report = log;
    if (r.cancelled()) return false;
    if (songs->empty()) {
        if (error) *error = ways.empty() ? plum::tr("no se encontró cómo pide el juego sus canciones")
                                         : plum::tr("no se encontró ninguna canción");
        return false;
    }
    return true;
}

std::vector<int16_t> SongRipper::render(const Song& song, int rate, double fadeSeconds) {
    const bool loops = song.loopSeconds > 0;
    const double seconds = loops ? song.seconds + song.loopSeconds + fadeSeconds : song.seconds;
    std::vector<int16_t> pcm;
    std::string error;
    if (!renderVgm(song.vgz, seconds, rate, &pcm, &error)) return {};
    if (loops) {
        const size_t frames = pcm.size() / 2;
        const size_t fade = std::min(frames, static_cast<size_t>(fadeSeconds * rate));
        for (size_t i = 0; i < fade; ++i) {
            const double g = static_cast<double>(fade - i) / static_cast<double>(fade);
            for (int c = 0; c < 2; ++c) {
                int16_t& v = pcm[(frames - fade + i) * 2 + static_cast<size_t>(c)];
                v = static_cast<int16_t>(std::lround(v * g));
            }
        }
    }
    return pcm;
}

}  // namespace plumpce
