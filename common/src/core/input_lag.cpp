#include "core/input_lag.h"

#include <algorithm>

namespace plum {

uint64_t pictureHash(const VideoFrame& frame) {
    // FNV-1a over the visible rows.
    uint64_t h = 1469598103934665603ull;
    const int width = std::clamp(frame.width, 0, VideoFrame::kMaxWidth);
    const int height = std::clamp(frame.height, 0, VideoFrame::kMaxHeight);
    for (int y = 0; y < height; ++y) {
        const uint32_t* row = frame.rgba.data() + static_cast<size_t>(y) * VideoFrame::kMaxWidth;
        for (int x = 0; x < width; ++x) {
            h = (h ^ row[x]) * 1099511628211ull;
        }
    }
    h = (h ^ static_cast<uint64_t>(width)) * 1099511628211ull;
    return (h ^ static_cast<uint64_t>(height)) * 1099511628211ull;
}

std::vector<InputLagOptions::Button> defaultLagButtons() {
    std::vector<InputLagOptions::Button> out;
    auto add = [&](const char* name, bool PadState::*button) {
        InputLagOptions::Button b;
        b.name = name;
        b.pad.*button = true;
        out.push_back(b);
    };
    add("up", &PadState::up);
    add("down", &PadState::down);
    add("left", &PadState::left);
    add("right", &PadState::right);
    add("a", &PadState::a);
    add("b", &PadState::b);
    add("c", &PadState::c);
    add("x", &PadState::x);
    add("y", &PadState::y);
    add("l", &PadState::l);
    add("r", &PadState::r);
    add("start", &PadState::start);
    return out;
}

InputLagProbe::InputLagProbe(const InputLagOptions& options) : options_(options) {
    options_.maxFrames = std::max(1, options_.maxFrames);
    options_.phases = std::max(1, options_.phases);
    buttons_ = options_.buttons.empty() ? defaultLagButtons() : options_.buttons;
    for (const auto& b : buttons_) result_.buttonNames.push_back(b.name);
    result_.buttonLag.assign(buttons_.size(), -1);
}

bool InputLagProbe::start(ConsoleBase& console) {
    if (!console.saveState(phaseState_, true)) {
        done_ = true;
        return false;
    }
    started_ = true;
    result_.ok = true;
    hashes_.assign(2 + buttons_.size(), {});
    return true;
}

bool InputLagProbe::step(ConsoleBase& console, int frames) {
    if (!started_ || done_) return false;
    if (!console.saveState(gameState_, true)) {
        result_.ok = false;
        done_ = true;
        return false;
    }
    const bool drawing = console.drawing();
    console.setDrawing(true);
    console.setQuiet(true);
    std::string error;
    bool ok = true;
    while (frames > 0 && ok && !done_) {
        // Where this run is: its start (the phase's state) or as far as it got.
        ok = console.loadState(frame_ == 0 ? phaseState_ : runState_, &error);
        if (!ok) break;
        const PadState pad = run_ < 2 ? PadState{} : buttons_[static_cast<size_t>(run_ - 2)].pad;
        console.setPads(pad, PadState{});
        std::vector<uint64_t>& hashes = hashes_[static_cast<size_t>(run_)];
        if (frame_ == 0) hashes.clear();
        while (frames > 0 && frame_ < options_.maxFrames) {
            console.runFrame();
            console.clearAudio();
            hashes.push_back(pictureHash(console.frame()));
            ++frame_;
            --frames;
            // A frame at rest from this phase is where the next one starts.
            if (run_ == 0 && frame_ == 1) ok = console.saveState(nextPhaseState_, true);
        }
        if (!ok) break;
        if (frame_ < options_.maxFrames) {
            ok = console.saveState(runState_, true);
            break;
        }
        frame_ = 0;
        if (++run_ < static_cast<int>(hashes_.size())) continue;
        finishPhase();
        run_ = 0;
        if (++phase_ >= options_.phases) done_ = true;
        else phaseState_.swap(nextPhaseState_);
    }
    if (!ok) {
        result_.ok = false;
        done_ = true;
    }
    console.setQuiet(false);
    console.loadState(gameState_, &error);
    console.clearAudio();
    console.setDrawing(drawing);
    return !done_;
}

void InputLagProbe::finishPhase() {
    const std::vector<uint64_t>& rest = hashes_[0];
    if (rest != hashes_[1]) result_.nondeterministic = true;
    int best = -1;
    std::string bestName;
    for (size_t b = 0; b < buttons_.size(); ++b) {
        const std::vector<uint64_t>& held = hashes_[2 + b];
        int lag = -1;
        for (size_t i = 0; i < held.size() && i < rest.size(); ++i)
            if (held[i] != rest[i]) {
                lag = static_cast<int>(i);
                break;
            }
        if (lag < 0) continue;
        if (result_.buttonLag[b] < 0 || lag < result_.buttonLag[b]) result_.buttonLag[b] = lag;
        if (best < 0 || lag < best) {
            best = lag;
            bestName = buttons_[b].name;
        }
    }
    result_.lag.push_back(best);
    result_.fastestButton.push_back(bestName);
    if (best >= 0) {
        result_.minLag = result_.minLag < 0 ? best : std::min(result_.minLag, best);
        result_.maxLag = std::max(result_.maxLag, best);
        sum_ += best;
        ++reacted_;
        result_.averageLag = static_cast<double>(sum_) / reacted_;
    }
}

InputLagResult measureInputLag(ConsoleBase& console, const InputLagOptions& options) {
    InputLagProbe probe(options);
    if (!probe.start(console)) return probe.result();
    while (probe.step(console, 1 << 20)) {
    }
    console.setPads(PadState{}, PadState{});
    return probe.result();
}

}  // namespace plum
