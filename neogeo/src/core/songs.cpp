#include "songs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <set>
#include <unordered_map>

#include "core/i18n.h"
#include "core/song_hunt.h"
#include "neogeo.h"
#include "vgm.h"

namespace plumneo {

namespace {

constexpr double kChipHz = 8000000.0;
constexpr double kMinLoop = 4;   // seconds: a shorter repeat is not the song's loop
constexpr int kSilent = 96;      // the loudest sample of a frame that still counts as quiet

bool musical(const VgmRecorder::Event& e) {
    // The timers' writes and the flags' resets come again and again whatever plays.
    if (e.port == 0 && ((e.reg >= 0x24 && e.reg <= 0x27) || e.reg == 0x1C)) return false;
    return true;
}

uint64_t eventKey(const VgmRecorder::Event& e) { return static_cast<uint64_t>(e.port) << 16 | e.reg << 8 | e.value; }

// Finds where a song starts again: the sound program's memory, each time the sound chip's
// timer wakes it (its tick), the same as at an earlier tick, and the same again tick after
// tick for as long as the song had played between them (up to half a minute).
class LoopFinder {
public:
    struct Loop {
        uint64_t start = 0, end = 0;  // clocks of the chip
    };
    // The first ticks only learn which bytes count ticks (change at nearly every one):
    // those are left out of the comparison.
    void tick(const uint8_t* ram, size_t size, uint64_t clock) {
        if (learned_ < kLearnTicks) {
            if (!last_.empty())
                for (size_t i = 0; i < size; ++i) changes_[i] += last_[i] != ram[i];
            last_.assign(ram, ram + size);
            if (++learned_ == kLearnTicks)
                for (size_t i = 0; i < size; ++i) counter_[i] = changes_[i] >= (kLearnTicks - 1) * 9 / 10;
            return;
        }
        uint64_t h = 1469598103934665603ull;
        for (size_t i = 0; i < size; ++i) h = (h ^ (counter_[i] ? 0 : ram[i])) * 1099511628211ull;
        ticks_.push_back({h, clock});
    }
    bool look(Loop* loop) {
        for (; hashed_ < ticks_.size(); ++hashed_) {
            const auto it = first_.find(ticks_[hashed_].hash);
            if (it == first_.end()) {
                first_.emplace(ticks_[hashed_].hash, hashed_);
                continue;
            }
            const double period = static_cast<double>(ticks_[hashed_].clock - ticks_[it->second].clock) / kChipHz;
            if (period >= kMinLoop) pending_.push_back({it->second, hashed_});
        }
        const uint64_t now = ticks_.empty() ? 0 : ticks_.back().clock;
        for (size_t i = 0; i < pending_.size();) {
            const auto [p, q] = pending_[i];
            const uint64_t span =
                std::min<uint64_t>(ticks_[q].clock - ticks_[p].clock, static_cast<uint64_t>(30 * kChipHz));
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
    static constexpr int kLearnTicks = 120;
    int learned_ = 0;
    std::vector<uint8_t> last_;
    int changes_[0x800] = {};
    bool counter_[0x800] = {};
    std::vector<Tick> ticks_;
    size_t hashed_ = 0;
    std::unordered_map<uint64_t, size_t> first_;
    std::vector<std::pair<size_t, size_t>> pending_;
};

int framePeak(const NeoGeo& ng) {
    int peak = 0;
    for (int16_t s : ng.audioSamples()) peak = std::max(peak, std::abs(static_cast<int>(s)));
    return peak;
}

}  // namespace

void NoteLoopFinder::write(const VgmRecorder::Event& e) {
    regs_[static_cast<size_t>(e.port * 0x100 + e.reg)] = e.value;
    if (e.port == 0 && e.reg == 0x28 && (e.value & 0xF0)) {
        const int base = (e.value & 4 ? 0x100 : 0) + (e.value & 3);
        add(e.clock, 1ull << 32 | (e.value & 0xF0u) << 16 | regs_[static_cast<size_t>(base + 0xA4)] << 8 |
                         regs_[static_cast<size_t>(base + 0xA0)]);
    } else if (e.port == 1 && e.reg == 0x00 && !(e.value & 0x80)) {
        for (int c = 0; c < 6; ++c)
            if (e.value >> c & 1)
                add(e.clock, 2ull << 32 | regs_[static_cast<size_t>(0x118 + c)] << 8 | regs_[static_cast<size_t>(0x110 + c)]);
    } else if (e.port == 0 && e.reg == 0x10 && (e.value & 0x80)) {
        add(e.clock, 3ull << 32 | regs_[0x13] << 8 | regs_[0x12]);
    }
}

bool NoteLoopFinder::look(uint64_t now, Loop* loop) {
    for (; indexed_ < notes_.size(); ++indexed_) {
        std::vector<uint32_t>& same = byKey_[notes_[indexed_].key];
        for (uint32_t p : same)
            if (notes_[indexed_].clock - notes_[p].clock >= static_cast<uint64_t>(kMinLoop * kChipHz))
                pending_.push_back({p, static_cast<uint32_t>(indexed_), static_cast<uint32_t>(indexed_)});
        same.push_back(static_cast<uint32_t>(indexed_));
    }
    for (size_t i = 0; i < pending_.size();) {
        Pending& c = pending_[i];
        const uint64_t period = notes_[c.q].clock - notes_[c.p].clock;
        const uint64_t span = std::min(period * 3 / 2, period + static_cast<uint64_t>(30 * kChipHz));
        bool same = true;
        for (; c.next < notes_.size() && notes_[c.next].clock <= notes_[c.q].clock + span; ++c.next)
            if (!matches(c.next, c.next - c.q + c.p, period)) {
                same = false;
                break;
            }
        if (!same) {
            pending_[i] = pending_.back();
            pending_.pop_back();
            continue;
        }
        if (now >= notes_[c.q].clock + span) {
            // From as early as it is the same.
            uint32_t p = c.p, q = c.q;
            while (p > 0 && matches(q - 1, p - 1, period)) --p, --q;
            // (Notes at the same time may be in another order: the start is a period before.)
            *loop = {notes_[q].clock - period, notes_[q].clock};
            return true;
        }
        ++i;
    }
    return false;
}

bool NoteLoopFinder::matches(size_t i, size_t j, uint64_t period) const {
    if (notes_[i].clock < period) return false;
    const uint64_t at = notes_[i].clock - period;
    const size_t from = j >= kAround ? j - kAround : 0, to = std::min(notes_.size(), j + kAround + 1);
    for (size_t k = from; k < to; ++k)
        if (notes_[k].key == notes_[i].key && (notes_[k].clock > at ? notes_[k].clock - at : at - notes_[k].clock) <= kSlack)
            return true;
    return false;
}

bool SongRipper::run(const RomSet& set, const Bios& bios, const Options& options, Progress* progress,
                     std::vector<Song>* songs, std::string* error, std::string* report) {
    songs->clear();
    auto ng = std::make_unique<NeoGeo>();
    ng->setBios(bios);
    ng->setClock(0);
    if (!ng->loadGame(set, error)) return false;
    ng->setSampleRate(44100);
    ng->setDrawing(false);
    const double fps = ng->refreshRate();
    // The game boots and its sound program starts (the BIOS's first, on an MVS). What the
    // game tells it once it has reset it (0x03), before any sound, is kept: Art of
    // Fighting's 0x07, Metal Slug's 0x04. The BIOS's own commands (0x01, 0x02) are not.
    std::vector<uint8_t> setup;
    bool setupDone = false;
    ng->onSoundCommand = [&](uint8_t c) {
        if (c == 0x03) {
            setup.clear();
            setupDone = false;
        } else if (c >= 0x04 && c <= 0x0F && !setupDone) {
            if (setup.size() < 8) setup.push_back(c);
        } else if (c >= 0x10) {
            setupDone = true;
        }
    };
    for (int f = 0; f < static_cast<int>(options.bootSeconds * fps); ++f) {
        if (progress && progress->cancel) return false;
        ng->runFrame();
        ng->clearAudio();
    }
    ng->onSoundCommand = nullptr;
    std::vector<uint8_t> booted;
    if (!ng->saveState(booted)) {
        if (error) *error = plum::tr("no se pudo guardar el estado del juego");
        return false;
    }

    VgmRecorder rec;
    ng->ym().onWrite = [&](int port, uint8_t reg, uint8_t value) { rec.write(port, reg, value, ng->ym().clockPosition()); };
    if (progress) progress->steps = options.last - options.first + 1;
    std::set<uint64_t> heard;  // what each song found starts with, to leave out the same again
    std::string log;
    char line[160];
    const int probeFrames = static_cast<int>(options.probeSeconds * fps);
    const int maxFrames = static_cast<int>(options.maxSeconds * fps);
    const int quietEnd = static_cast<int>(3 * fps);  // this long quiet: the song has ended
    // Once as the game boots it, and, if nothing came out, again with what the game told the
    // sound program after its reset said again after each of ours (Metal Slug's 0x04 would
    // stop its own songs; without its 0x07 Art of Fighting plays none).
    for (int pass = 0; pass < 2; ++pass) {
        const bool withSetup = pass == 1;
        if (withSetup && (!songs->empty() || setup.empty() || (progress && progress->cancel))) break;
        heard.clear();
        log.clear();
        for (int number = options.first; number <= options.last; ++number) {
            if (progress) {
                if (progress->cancel) break;
                progress->step = number - options.first;
            }
            std::string why;
            if (!ng->loadState(booted, &why)) {
                if (error) *error = why;
                return false;
            }
            ng->setSoundOnly(true);
            // The sound program's reset: what was playing stops.
            ng->sendSoundCommand(0x03);
            int quiet = 0;
            for (int f = 0; f < static_cast<int>(2 * fps) && (f < 20 || quiet < 15); ++f) {
                ng->runFrame();
                quiet = framePeak(*ng) < kSilent ? quiet + 1 : 0;
                ng->clearAudio();
            }
            if (withSetup)
                for (uint8_t c : setup) {
                    ng->sendSoundCommand(c);
                    for (int f = 0; f < 3; ++f) {
                        ng->runFrame();
                        ng->clearAudio();
                    }
                }
            rec.begin(ng->ym());
            const size_t first = rec.events().size();
            const uint64_t start = rec.startClock();
            ng->sendSoundCommand(static_cast<uint8_t>(number));
            LoopFinder finder;
            LoopFinder::Loop loop;
            ng->onSoundTick = [&] { finder.tick(ng->z80Ram(), 0x800, ng->ym().clockPosition()); };
            NoteLoopFinder byNotes;
            size_t noted = first;
            bool looped = false;
            int soundFrom = -1, soundTo = -1, frame = 0;
            for (; frame < maxFrames; ++frame) {
                ng->runFrame();
                if (framePeak(*ng) >= kSilent) {
                    if (soundFrom < 0) soundFrom = frame;
                    soundTo = frame;
                }
                ng->clearAudio();
                if (soundFrom < 0 && frame >= probeFrames) break;            // nothing
                if (soundTo >= 0 && frame - soundTo >= quietEnd) break;      // it ended
                if (frame % 30 == 29) {  // it repeats
                    for (; noted < rec.events().size(); ++noted) byNotes.write(rec.events()[noted]);
                    NoteLoopFinder::Loop l;
                    if (finder.look(&loop)) looped = true;
                    else if (byNotes.look(ng->ym().clockPosition(), &l)) {
                        loop = {l.start, l.end};
                        looped = true;
                    }
                    if (looped) break;
                }
                if (progress && progress->cancel) break;
            }
            ng->onSoundTick = nullptr;
            if (progress && progress->cancel) break;
            const double sounded = soundFrom < 0 ? 0 : (soundTo - soundFrom + 1) / fps;
            const double loopSeconds = looped ? static_cast<double>(loop.end - loop.start) / kChipHz : 0;
            if (soundFrom < 0) continue;
            if (looped ? loopSeconds < options.minSeconds && sounded < options.minSeconds : sounded < options.minSeconds) {
                std::snprintf(line, sizeof line, "%02X: un sonido de %.1f s\n", number, sounded);
                log += line;
                continue;
            }
            const uint64_t end = looped ? loop.end
                                        : std::min(start + static_cast<uint64_t>((soundTo + 1 + fps / 2) / fps * kChipHz),
                                                   ng->ym().clockPosition());
            // The same song for another number (or the same music with another start): left out.
            uint64_t sig = 1469598103934665603ull;
            size_t counted = 0;
            for (size_t k = first; k < rec.events().size() && counted < 400; ++k) {
                const VgmRecorder::Event& e = rec.events()[k];
                if (e.clock >= end) break;
                if (!musical(e)) continue;
                sig = (sig ^ eventKey(e)) * 1099511628211ull;
                ++counted;
            }
            if (!heard.insert(sig).second) {
                std::snprintf(line, sizeof line, "%02X: la misma canción que otro número\n", number);
                log += line;
                continue;
            }
            Song song;
            song.number = number;
            song.seconds = static_cast<double>(end - start) / kChipHz;
            song.loopSeconds = loopSeconds;
            VgmRecorder::Tag tag;
            tag.title = plum::trf("Canción %02d", static_cast<int>(songs->size() + 1));
            tag.game = setTitle(set.name);
            char notes[64];
            std::snprintf(notes, sizeof notes, "Sound command %02X", number);
            tag.notes = notes;
            song.vgz = rec.finish(tag, end, looped ? loop.start : 0, set.vA, set.vB);
            if (looped)
                std::snprintf(line, sizeof line, "%02X: canción de %.1f s, vuelve a empezar a los %.1f s\n", number, song.seconds,
                              static_cast<double>(loop.start - start) / kChipHz);
            else
                std::snprintf(line, sizeof line, "%02X: canción de %.1f s, sin bucle\n", number, song.seconds);
            log += line;
            songs->push_back(std::move(song));
            if (progress) progress->found = static_cast<int>(songs->size());
        }
    }
    ng->ym().onWrite = nullptr;
    if (progress) progress->step = progress->steps.load();
    if (report) *report = log;
    if (songs->empty()) {
        if (error && error->empty()) *error = plum::tr("no se encontró ninguna canción");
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
    if (loops) plum::SongHunt::fadeOut(&pcm, rate, fadeSeconds);
    return pcm;
}

}  // namespace plumneo
