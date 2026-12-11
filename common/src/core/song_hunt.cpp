#include "song_hunt.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

#include "i18n.h"

namespace plum {

namespace {

constexpr double kMinLoop = 4;  // seconds: a shorter repeat is not the song's loop
constexpr size_t kMaxCandidates = 64, kMaxMore = 16;
constexpr int kRegs = 8;  // the most registers a machine tells of

// Finds where a song starts again from one hash a tick (each time the sound program's
// interrupt comes): a tick the same as an earlier one, and the same again tick after tick
// for `span` times as long as the song had played between them (up to half a minute
// more).
class Repeats {
public:
    struct Loop {
        uint64_t start = 0, end = 0;  // sound clocks
    };
    Repeats(double clockHz, double span) : clockHz_(clockHz), span_(span) {}
    void tick(uint64_t hash, uint64_t clock) { ticks_.push_back({hash, clock}); }
    bool look(Loop* loop) {
        for (; hashed_ < ticks_.size(); ++hashed_) {
            const auto it = first_.find(ticks_[hashed_].hash);
            if (it == first_.end()) {
                first_.emplace(ticks_[hashed_].hash, hashed_);
                continue;
            }
            const double period = static_cast<double>(ticks_[hashed_].clock - ticks_[it->second].clock) / clockHz_;
            if (period >= kMinLoop) pending_.push_back({it->second, hashed_});
        }
        const uint64_t now = ticks_.empty() ? 0 : ticks_.back().clock;
        for (size_t i = 0; i < pending_.size();) {
            const auto [p, q] = pending_[i];
            const uint64_t period = ticks_[q].clock - ticks_[p].clock;
            const uint64_t span = std::min<uint64_t>(static_cast<uint64_t>(static_cast<double>(period) * span_),
                                                     period + static_cast<uint64_t>(30 * clockHz_));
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
    double clockHz_, span_;
    std::vector<Tick> ticks_;
    size_t hashed_ = 0;
    std::unordered_map<uint64_t, size_t> first_;
    std::vector<std::pair<size_t, size_t>> pending_;
};

// The sound program's RAM at each tick: the song starts again where it is the same as
// at an earlier tick (for as long again as between them). The first ticks also learn which
// bytes do not count (they change at nearly every one): those are left out. Its memory may
// hold counters that never come back (a clock of the game's), so the chip's writes between
// ticks are watched too: the same for once and a half the time between them.
class LoopFinder {
public:
    using Loop = Repeats::Loop;
    LoopFinder(const SongHuntMachine& m, double clockHz)
        : m_(m), size_(m.ramSize()), ram_(clockHz, 1), writes_(clockHz, 1.5), changes_(size_), skip_(size_) {
        for (uint32_t i = 0; i < size_; ++i) skip_[i] = m.stackByte(i);
    }
    void tick(const uint8_t* ram, uint64_t clock) {
        uint64_t w = 1469598103934665603ull;
        for (; written_ < m_.events(); ++written_)
            if (m_.eventSteady(written_)) w = (w ^ m_.eventKey(written_)) * 1099511628211ull;
        writes_.tick(w, clock);
        if (learned_ < kLearnTicks) {
            if (!learning_.empty())
                for (uint32_t i = 0; i < size_; ++i) changes_[i] += learning_.back().ram[i] != ram[i];
            learning_.push_back({std::vector<uint8_t>(ram, ram + size_), clock});
            if (++learned_ == kLearnTicks) {
                for (uint32_t i = 0; i < size_; ++i) skip_[i] = skip_[i] || changes_[i] >= (kLearnTicks - 1) * 9 / 10;
                // The ticks it learned from count too: a song may loop back to its start.
                for (const Snapshot& s : learning_) ram_.tick(hash(s.ram.data()), s.clock);
                learning_.clear();
            }
            return;
        }
        ram_.tick(hash(ram), clock);
    }
    bool look(Loop* loop) { return ram_.look(loop) || writes_.look(loop); }

private:
    struct Snapshot {
        std::vector<uint8_t> ram;
        uint64_t clock;
    };
    uint64_t hash(const uint8_t* ram) const {
        uint64_t h = 1469598103934665603ull;
        for (uint32_t i = 0; i < size_; ++i) h = (h ^ (skip_[i] ? 0 : ram[i])) * 1099511628211ull;
        return h;
    }
    static constexpr int kLearnTicks = 120;
    const SongHuntMachine& m_;
    uint32_t size_;
    Repeats ram_, writes_;
    size_t written_ = 0;
    int learned_ = 0;
    std::vector<Snapshot> learning_;
    std::vector<int> changes_;
    std::vector<char> skip_;
};

// What the game's main program does, watched: the routines it calls (with what in its
// registers) and the bytes it writes, and which interrupt writes the sound chip (its
// steady writes: the one that plays the song, not a timer's stream of samples).
class Watcher : public SongHuntEvents {
public:
    struct Call {
        uint64_t context = 0;
        int count = 0, firstFrame = -1, lastFrame = -1;
        std::set<uint8_t> values[kRegs];
        // How often each register held each value (the routine may take two: what to do
        // and with what, as "play" and the song).
        std::map<uint8_t, int> tally[kRegs];
        // The bytes of RAM the main program wrote just before calling it (its argument
        // may be one), with what.
        std::map<uint32_t, std::set<uint8_t>> args;
        // And the first it wrote after calling it, before calling another (the routine's
        // own writes, if it writes).
        std::set<uint32_t> wrote;
    };
    struct Byte {
        int writes = 0, firstFrame = -1;
        std::set<uint8_t> values;
        bool readInInterrupt = false;
        // How often an interrupt wrote it soon after the main program did: a request taken
        // and cleared, as a sound program does with the number it is asked for.
        int taken = 0, lastWrite = -1000;
        int cleared = 0;  // of those, how often it wrote 0 there (over a number)
        uint8_t lastValue = 0;
    };
    explicit Watcher(const SongHuntMachine& m) : bytes(m.ramSize()), machine_(m) {}
    int frame = 0;
    bool watching = true;
    std::map<uint32_t, Call> calls;  // by address
    std::vector<Byte> bytes;
    std::map<uint32_t, int> soundByVector;
    std::function<void(uint32_t)> onInterrupt;

    void called(uint32_t address, uint64_t context, const uint8_t* regs, int count) override {
        if (!watching || !vectors_.empty()) return;
        Call& c = calls[address];
        if (c.count++ == 0) {
            c.context = context;
            c.firstFrame = frame;
        }
        c.lastFrame = frame;
        for (int i = 0; i < std::min(count, kRegs); ++i) {
            if (c.values[i].size() < 64) c.values[i].insert(regs[i]);
            if (c.tally[i].size() < 64 || c.tally[i].count(regs[i])) ++c.tally[i][regs[i]];
        }
        for (const auto& [offset, value] : recent_) {
            if (c.args.size() >= 16 && !c.args.count(offset)) continue;
            std::set<uint8_t>& v = c.args[offset];
            if (v.size() < 64) v.insert(value);
        }
        recent_.clear();
        last_ = &c;
        wroteSince_ = 0;
    }
    void interrupted(uint32_t vector) override {
        vectors_.push_back(vector);
        if (onInterrupt) onInterrupt(vector);
    }
    void returned() override {
        if (!vectors_.empty()) vectors_.pop_back();
    }
    void ram(uint32_t i, uint8_t value, bool write) override {
        if (!watching || i >= bytes.size() || machine_.stackByte(i)) return;
        Byte& b = bytes[i];
        if (vectors_.empty()) {
            if (write) {
                if (b.writes++ == 0) b.firstFrame = frame;
                b.lastWrite = frame;
                b.lastValue = value;
                if (b.values.size() < 64) b.values.insert(value);
                if (last_ && wroteSince_++ < 8) last_->wrote.insert(i);
                if (recent_.size() == 8) recent_.erase(recent_.begin());
                recent_.emplace_back(i, value);
            }
        } else if (!write) {
            b.readInInterrupt = true;
        } else if (b.readInInterrupt && frame - b.lastWrite <= 4) {
            ++b.taken;
            b.cleared += value == 0 && b.lastValue != 0;
            b.lastWrite = -1000;
        }
    }
    void sound(bool steady) override {
        if (watching && steady) ++soundByVector[vectors_.empty() ? kMainProgram : vectors_.back()];
    }
    // Where the sound program runs when it is the game's own program, not an interrupt
    // (each frame, after waiting for the screen).
    static constexpr uint32_t kMainProgram = 0xFFFFFFFF;
    void reset() { vectors_.clear(); }

private:
    const SongHuntMachine& machine_;
    std::vector<uint32_t> vectors_;
    std::vector<std::pair<uint32_t, uint8_t>> recent_;  // the main program's last writes
    Call* last_ = nullptr;  // the routine it called last
    int wroteSince_ = 0;
};

// A way of asking for a song.
struct Way {
    bool routine = false;
    uint32_t id = 0;  // the routine's address, or the byte's offset in RAM
    int reg = 0;
    int64_t arg = -1;  // a routine's: the byte of RAM it takes the number in, if not a register
    int others[kRegs] = {-1, -1, -1, -1, -1, -1, -1, -1};  // a routine's other registers, as the game most often set them (-1: as they are)
    Watcher::Call call;
    std::vector<uint8_t> from;  // the machine when it is asked
    int score = 0;
    bool taken = false;  // a byte the sound program takes the number from and clears
    bool queued = false;  // a routine that writes such a byte, tried with its other registers set
    std::string text(const std::vector<std::string>& names) const {
        char s[64];
        if (routine && arg >= 0) {
            std::snprintf(s, sizeof s, "rutina %06X (byte %04X)", id, static_cast<unsigned>(arg));
            return s;
        }
        if (!routine) {
            std::snprintf(s, sizeof s, "byte %04X de la RAM", id);
            return s;
        }
        std::snprintf(s, sizeof s, "rutina %06X (", id);
        std::string t = s + names[static_cast<size_t>(reg)];
        for (size_t i = 0; i < names.size(); ++i)
            if (others[i] >= 0) {
                std::snprintf(s, sizeof s, ", %s=%02X", names[i].c_str(), others[i]);
                t += s;
            }
        return t + ")";
    }
};

class Hunter {
public:
    Hunter(SongHuntMachine& m, const SongHunt::Options& o, SongHunt::Progress* p)
        : m_(m), options_(o), progress_(p), watcher_(m) {
        m_.setEvents(&watcher_);
        std::string name;
        for (const char* c = m.registers();; ++c) {
            if (*c && *c != ' ') {
                name += *c;
                continue;
            }
            if (!name.empty() && names_.size() < kRegs) names_.push_back(name);
            name.clear();
            if (!*c) break;
        }
    }
    ~Hunter() { m_.setEvents(nullptr); }

    bool cancelled() const { return progress_ && progress_->cancel; }

    // A line of the report: kept, and told as it comes.
    void say(std::string* log, const char* line) const {
        *log += line;
        if (options_.onReport) options_.onReport(line);
    }

    // The game runs, watched, a state kept each second.
    void watch() {
        const double fps = m_.fps();
        const int second = static_cast<int>(std::lround(fps));
        const int frames = static_cast<int>(options_.watchSeconds * fps);
        for (int f = 0; f < frames && !cancelled(); ++f) {
            if (f % second == 0) {
                states_.emplace_back();
                m_.save(&states_.back());
            }
            watcher_.frame = f;
            m_.runFrame(f >= 4 * second && f % (5 * second) < 6);  // Start now and then, past the title
        }
        watcher_.watching = false;
        // The interrupt that writes the chip most; the main program only if it writes it far
        // more (it also starts the sound off, and plays the odd effect).
        int best = 0;
        for (const auto& [vector, n] : watcher_.soundByVector)
            if (vector != Watcher::kMainProgram && n > best) {
                best = n;
                tickVector_ = vector;
            }
        const auto main = watcher_.soundByVector.find(Watcher::kMainProgram);
        if (main != watcher_.soundByVector.end() && main->second > 4 * best) tickVector_ = Watcher::kMainProgram;
    }

    // The ways the game may ask for a song.
    std::vector<Way> candidates() {
        std::vector<Way> ways, queued, high;
        const int frames = watcher_.frame + 1;
        const int regs = static_cast<int>(names_.size());
        for (const auto& [address, c] : watcher_.calls) {
            if (c.count > 64 || c.count > frames / 4) continue;
            // (Of the first four: the others, if the machine tells of more, are tried after.)
            int reg = 0;
            for (int r = 1; r < std::min(regs, 4); ++r)
                if (c.values[r].size() > c.values[reg].size()) reg = r;
            Way w;
            w.routine = true;
            w.id = address;
            w.reg = reg;
            w.call = c;
            // Or with its number in a byte written just before: the one written with the
            // most values, if more than the register's.
            int64_t arg = -1;
            size_t most = c.values[reg].size();
            for (const auto& [offset, v] : c.args)
                if (v.size() > most) {
                    most = v.size();
                    arg = offset;
                }
            if (arg >= 0) {
                Way a = w;
                a.arg = arg;
                a.call.values[a.reg] = c.args.at(static_cast<uint32_t>(arg));
                ways.push_back(std::move(a));
            }
            // A routine that writes a byte the sound program takes and clears may be how the
            // game asks (it queues the request): with its number in any register the game
            // gave it more than one value in, the others as the game most often set them
            // (it may take what to do in one, "play", and the song in another).
            bool feeds = false;
            for (uint32_t i : c.wrote) {
                // (Taken once for each time the main program wrote it, and nearly always
                // cleared: a request, not a variable both change.)
                const Watcher::Byte& b = watcher_.bytes[i];
                feeds = feeds || (b.cleared > 0 && b.taken <= b.writes && b.writes <= 64 && b.cleared * 10 >= b.taken * 9);
            }
            for (int r = 0; feeds && r < regs; ++r) {
                if (c.values[r].size() < 2) continue;
                Way o = w;
                o.reg = r;
                o.queued = true;
                for (int i = 0; i < regs; ++i) {
                    if (i == r || c.tally[i].empty()) continue;
                    const auto most = std::max_element(c.tally[i].begin(), c.tally[i].end(),
                                                       [](const auto& a, const auto& b) { return a.second < b.second; });
                    o.others[i] = most->first;
                }
                queued.push_back(std::move(o));
            }
            // Or in a register past the first four (a high byte, as DH), if the game gave it
            // as many values or more.
            for (int r = 4; r < regs; ++r)
                if (c.values[r].size() >= 2 && c.values[r].size() >= c.values[reg].size()) {
                    Way h = w;
                    h.reg = r;
                    high.push_back(std::move(h));
                }
            ways.push_back(std::move(w));
        }
        for (uint32_t i = 0; i < watcher_.bytes.size(); ++i) {
            const Watcher::Byte& b = watcher_.bytes[i];
            if (!b.writes || b.writes > 64 || !b.readInInterrupt) continue;
            if (b.values.size() == 1 && *b.values.begin() == 0) continue;
            Way w;
            w.id = i;
            w.call.firstFrame = b.firstFrame;
            w.call.lastFrame = b.lastWrite;
            w.call.count = b.writes;
            w.call.values[0] = b.values;
            w.taken = b.taken > 0;
            ways.push_back(std::move(w));
        }
        // The bytes the sound program takes its number from first; then those used with the
        // most different numbers (a game asks for its songs and effects with many), then the
        // rarest (it asks seldom).
        std::stable_sort(ways.begin(), ways.end(), [](const Way& a, const Way& b) {
            if (a.taken != b.taken) return a.taken;
            const size_t na = std::min<size_t>(a.call.values[a.reg].size(), 8), nb = std::min<size_t>(b.call.values[b.reg].size(), 8);
            return na != nb ? na > nb : a.call.count < b.call.count;
        });
        if (ways.size() > kMaxCandidates) ways.resize(kMaxCandidates);
        // Then the queueing routines and the numbers in the other registers, the rarest
        // first.
        auto rarest = [](const Way& a, const Way& b) { return a.call.count < b.call.count; };
        std::stable_sort(queued.begin(), queued.end(), rarest);
        std::stable_sort(high.begin(), high.end(), rarest);
        queued.insert(queued.end(), high.begin(), high.end());
        if (queued.size() > kMaxMore) queued.resize(kMaxMore);
        ways.insert(ways.end(), queued.begin(), queued.end());
        return ways;
    }

    // Tries a way: from a moment before the game first used it, with a few numbers. Its
    // score is how many different songs they make (sounds on two voices at least).
    void tryWay(Way& w, bool alone) {
        const double fps = m_.fps();
        const size_t second = static_cast<size_t>(std::max(0, w.call.firstFrame) / std::lround(fps));
        const size_t lastSecond = static_cast<size_t>(std::max(0, w.call.lastFrame) / std::lround(fps));
        // Up to 8 of the numbers the game used, from all over their range (its songs may be
        // the high ones, its effects the low), and 1-4.
        const std::vector<uint8_t> used(w.call.values[w.reg].begin(), w.call.values[w.reg].end());
        std::set<uint8_t> values;
        for (size_t k = 0; k < std::min<size_t>(used.size(), 8); ++k) values.insert(used[k * used.size() / std::min<size_t>(used.size(), 8)]);
        for (uint8_t v : std::initializer_list<uint8_t>{1, 2, 3, 4}) values.insert(v);
        for (size_t s : {second, second + 1, lastSecond}) {
            if (s >= states_.size() || (s == lastSecond && (s <= second + 1 || !w.queued))) continue;
            std::set<uint64_t> sounds;
            for (uint8_t v : values) {
                if (cancelled()) return;
                uint64_t sig = 0;
                if (probe(w, states_[s], v, alone, static_cast<int>(3 * fps), &sig)) sounds.insert(sig);
            }
            if (static_cast<int>(sounds.size()) > w.score) {
                w.score = static_cast<int>(sounds.size());
                w.from = states_[s];
            }
        }
    }

    // Asks with `value` and listens: whether it sounded, and what it played at the end
    // (past what a sound effect at its start would have played over).
    bool probe(const Way& w, const std::vector<uint8_t>& from, uint8_t value, bool alone, int frames, uint64_t* sig) {
        if (!start(w, from, value, alone)) return false;
        int sounded = 0;
        uint64_t late = 0;
        for (int f = 0; f < frames; ++f) {
            if (f == frames * 2 / 3) late = m_.soundClock();
            if (m_.runFrame(false) >= options_.quiet) ++sounded;
        }
        m_.stopRecording();
        *sig = signature(late, m_.soundClock());
        return sounded >= frames / 3 && m_.voices() >= 2;
    }

    // From `from`, with only the interrupts running (`alone`), asks for `value`, recording.
    bool start(const Way& w, const std::vector<uint8_t>& from, uint8_t value, bool alone) {
        if (!m_.load(from)) return false;
        watcher_.reset();
        m_.setInterruptsOnly(false);
        m_.beginRecording();
        if (w.arg >= 0) m_.ram()[w.arg] = value;
        if (w.routine) {
            int regs[kRegs];
            std::copy(std::begin(w.others), std::end(w.others), regs);
            regs[w.reg % kRegs] = value;
            m_.call(w.id, w.call.context, regs);
        }
        else m_.ram()[w.id] = value;
        m_.setInterruptsOnly(alone);
        return true;
    }

    // What the chip was told between two clocks: its steady writes, whatever their order (so
    // a loop gives the same wherever it is cut).
    uint64_t signature(uint64_t from, uint64_t to) const {
        uint64_t sig = 0;
        for (size_t k = 0; k < m_.events(); ++k) {
            const uint64_t clock = m_.eventClock(k);
            if (clock < from || !m_.eventSteady(k)) continue;
            if (clock >= to) break;
            uint64_t x = m_.eventKey(k) + 0x9E3779B97F4A7C15ull;  // splitmix64
            x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
            x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
            sig += x ^ (x >> 31);
        }
        return sig;
    }

    // Every number, the way found: the songs.
    void rip(const Way& w, bool alone, std::vector<SongHunt::Song>* songs, std::string* log) {
        const double fps = m_.fps(), hz = m_.soundClockHz();
        const int probeFrames = static_cast<int>(options_.probeSeconds * fps);
        const int maxFrames = static_cast<int>(options_.maxSeconds * fps);
        const int quietEnd = static_cast<int>(3 * fps);
        std::set<uint64_t> heard;
        char line[160];
        // What plays when nothing is asked for (the game's music then, or silence), from 3 to
        // 6 seconds on: a number that plays the same by then asked for no song (an effect
        // over it, or nothing).
        const int already = static_cast<int>(6 * fps);
        auto late = [&](uint64_t from) {
            std::set<uint32_t> keys;
            const uint64_t a = from + static_cast<uint64_t>(3 * hz), b = from + static_cast<uint64_t>(6 * hz);
            for (size_t k = 0; k < m_.events(); ++k) {
                const uint64_t clock = m_.eventClock(k);
                if (clock >= b) break;
                if (clock >= a && m_.eventSteady(k)) keys.insert(m_.eventKey(k));
            }
            return keys;
        };
        // (Nearly the same writes: the request itself moves the interrupts a little.)
        auto same = [](const std::set<uint32_t>& x, const std::set<uint32_t>& y) {
            size_t both = 0;
            for (uint32_t k : x) both += y.count(k);
            const size_t either = x.size() + y.size() - both;
            return either == 0 || both * 10 >= either * 9;
        };
        std::set<uint32_t> before;
        if (m_.load(w.from)) {
            watcher_.reset();
            m_.setInterruptsOnly(alone);
            m_.beginRecording();
            for (int frame = 0; frame < already; ++frame) m_.runFrame(false);
            m_.stopRecording();
            before = late(m_.recordingStart());
        }
        const int first = std::clamp(options_.first, 0, 255), last = std::clamp(options_.last, first, 255);
        if (progress_) progress_->steps = last - first + 1;
        for (int number = first; number <= last && !cancelled(); ++number) {
            if (progress_) progress_->step = number - first;
            if (!start(w, w.from, static_cast<uint8_t>(number), alone)) break;
            const uint64_t from = m_.recordingStart();
            LoopFinder finder(m_, hz);
            LoopFinder::Loop loop;
            watcher_.onInterrupt = [&](uint32_t vector) {
                if (vector == tickVector_) finder.tick(m_.ram(), m_.soundClock());
            };
            bool looped = false;
            int soundFrom = -1, soundTo = -1;
            for (int frame = 0; frame < maxFrames && !cancelled(); ++frame) {
                if (m_.runFrame(false) >= options_.quiet) {
                    if (soundFrom < 0) soundFrom = frame;
                    soundTo = frame;
                }
                if (tickVector_ == Watcher::kMainProgram) finder.tick(m_.ram(), m_.soundClock());
                if (soundFrom < 0 && frame >= probeFrames) break;
                if (soundTo >= 0 && frame - soundTo >= quietEnd) break;
                if (frame == already && same(late(from), before)) {
                    soundFrom = -2;
                    break;
                }
                if (frame % 30 == 29 && finder.look(&loop)) {
                    looped = true;
                    break;
                }
            }
            watcher_.onInterrupt = nullptr;
            m_.stopRecording();
            if (cancelled()) break;
            if (soundFrom == -2) {
                std::snprintf(line, sizeof line, "%02X: lo mismo que sin pedir nada\n", number);
                say(log, line);
            }
            if (soundFrom < 0) continue;
            const double sounded = (soundTo - soundFrom + 1) / fps;
            const double loopSeconds = looped ? static_cast<double>(loop.end - loop.start) / hz : 0;
            const int voices = m_.voices();
            if ((looped ? loopSeconds < options_.minSeconds && sounded < options_.minSeconds : sounded < options_.minSeconds) ||
                voices < 2) {
                std::snprintf(line, sizeof line, "%02X: un sonido de %.1f s en %d canales\n", number, sounded, voices);
                say(log, line);
                continue;
            }
            const uint64_t end = looped ? loop.end
                                        : std::min(from + static_cast<uint64_t>((soundTo + 1 + fps / 2) / fps * hz), m_.soundClock());
            // The same song asked by another number: the same loop, or the same notes.
            if (!heard.insert(signature(looped ? loop.start : from, end)).second) {
                std::snprintf(line, sizeof line, "%02X: la misma canción que otro número\n", number);
                say(log, line);
                continue;
            }
            SongHunt::Song song;
            song.number = number;
            song.seconds = static_cast<double>(end - from) / hz;
            song.loopSeconds = loopSeconds;
            song.vgz = m_.finish(trf("Canción %02d", static_cast<int>(songs->size() + 1)), options_.game,
                                 w.text(names_) + " " + std::to_string(number), end, looped ? loop.start : 0);
            if (looped)
                std::snprintf(line, sizeof line, "%02X: canción de %.1f s, vuelve a empezar a los %.1f s\n", number, song.seconds,
                              static_cast<double>(loop.start - from) / hz);
            else
                std::snprintf(line, sizeof line, "%02X: canción de %.1f s, sin bucle\n", number, song.seconds);
            say(log, line);
            songs->push_back(std::move(song));
            if (progress_) progress_->found = static_cast<int>(songs->size());
        }
    }

private:
    SongHuntMachine& m_;
    const SongHunt::Options& options_;
    SongHunt::Progress* progress_;
    Watcher watcher_;
    std::vector<std::vector<uint8_t>> states_;
    uint32_t tickVector_ = 0;

public:
    std::vector<std::string> names_;  // the registers' names, as the machine numbers them
};

}  // namespace

bool SongHunt::run(SongHuntMachine& machine, const Options& options, Progress* progress, std::vector<Song>* songs,
                   std::string* error, std::string* report) {
    songs->clear();
    Hunter h(machine, options, progress);
    std::string log;
    h.watch();
    std::vector<Way> ways = h.candidates();
    char line[160];
    std::snprintf(line, sizeof line, "%zu formas de pedir canciones que probar\n", ways.size());
    h.say(&log, line);
    // With only the interrupts running first (the game's own requests out of the way);
    // if nothing sounds so, with the whole game.
    for (bool alone : {true, false}) {
        for (Way& w : ways) {
            if (h.cancelled()) break;
            w.score = 0;
            h.tryWay(w, alone);
        }
        for (const Way& w : ways)
            if (w.score > 1) {
                std::snprintf(line, sizeof line, "  %s: %d sonidos distintos%s\n", w.text(h.names_).c_str(), w.score,
                              alone ? "" : " (con el juego corriendo)");
                h.say(&log, line);
            }
        const auto best = std::max_element(ways.begin(), ways.end(), [](const Way& a, const Way& b) {
            return a.score != b.score ? a.score < b.score : a.taken < b.taken;
        });
        if (best == ways.end() || best->score < 2) continue;
        std::snprintf(line, sizeof line, "se piden con %s%s (%d sonidos distintos)\n", best->text(h.names_).c_str(),
                      alone ? "" : ", con el juego corriendo", best->score);
        h.say(&log, line);
        h.rip(*best, alone, songs, &log);
        break;
    }
    if (progress) progress->step = progress->steps.load();
    if (report) *report = log;
    if (h.cancelled()) return false;
    if (songs->empty()) {
        if (error) *error = ways.empty() ? tr("no se encontró cómo pide el juego sus canciones") : tr("no se encontró ninguna canción");
        return false;
    }
    return true;
}

void SongHunt::fadeOut(std::vector<int16_t>* pcm, int rate, double seconds) {
    const size_t frames = pcm->size() / 2;
    const size_t fade = std::min(frames, static_cast<size_t>(seconds * rate));
    for (size_t i = 0; i < fade; ++i) {
        const double g = static_cast<double>(fade - i) / static_cast<double>(fade);
        for (size_t c = 0; c < 2; ++c) {
            int16_t& v = (*pcm)[(frames - fade + i) * 2 + c];
            v = static_cast<int16_t>(std::lround(v * g));
        }
    }
}

}  // namespace plum
