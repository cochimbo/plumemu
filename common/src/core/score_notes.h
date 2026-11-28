#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>

namespace plum {

// The notes a console's music played lately, for the score (Sonido > Partitura): each
// voice's notes at the chip's pitch, rounded, on the console's own sound clock. Both
// families' synthesizers keep them, so the score is the same for all the consoles.
struct ScoreNote {
    int voice = 0;
    int note = 60;           // MIDI note
    uint64_t start = 0;      // the sound clock
    uint64_t end = 0;        // 0 while it still sounds
    uint32_t fingerprint = 0;
};
using Score = std::deque<ScoreNote>;

// Writes the notes down as they start and end, up to a limit (the oldest go first).
class ScoreRecorder {
public:
    static constexpr size_t kNotes = 4096;
    static constexpr int kMaxVoices = 32;

    const Score& notes() const { return notes_; }
    void setLimit(size_t notes) { limit_ = notes; }
    // The clock the music has reached: back in time (a savestate, rewinding, a track
    // played again), what came before is no longer what the score has.
    void setClock(uint64_t clock) {
        if (clock < clock_) clear();
        clock_ = clock;
    }
    uint64_t clock() const { return clock_; }
    void start(int voice, int note, uint64_t clock, uint32_t fingerprint) {
        if (voice < 0 || voice >= kMaxVoices || note < 0 || note > 127) return;
        end(voice, clock);
        scored_[static_cast<size_t>(voice)] = note;
        while (notes_.size() >= limit_ && !notes_.empty()) notes_.pop_front();
        notes_.push_back({voice, note, clock, 0, fingerprint});
    }
    void end(int voice, uint64_t clock) {
        if (voice < 0 || voice >= kMaxVoices || scored_[static_cast<size_t>(voice)] < 0) return;
        scored_[static_cast<size_t>(voice)] = -1;
        for (auto it = notes_.rbegin(); it != notes_.rend(); ++it)
            if (it->voice == voice && it->end == 0) {
                it->end = clock > it->start ? clock : it->start + 1;
                break;
            }
    }
    // The note a voice is held on now, -1 if none.
    int scored(int voice) const { return voice >= 0 && voice < kMaxVoices ? scored_[static_cast<size_t>(voice)] : -1; }
    void endAll(uint64_t clock) {
        for (int v = 0; v < kMaxVoices; ++v) end(v, clock);
    }
    void clear() {
        notes_.clear();
        scored_.fill(-1);
        clock_ = 0;
    }

private:
    Score notes_;
    size_t limit_ = kNotes;
    uint64_t clock_ = 0;
    std::array<int, kMaxVoices> scored_ = filled();
    static std::array<int, kMaxVoices> filled() {
        std::array<int, kMaxVoices> a{};
        a.fill(-1);
        return a;
    }
};

}  // namespace plum
