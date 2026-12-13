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

namespace {

// The hashes of `count` frames run from the state with that pad held.
bool runFrom(ConsoleBase& console, const std::vector<uint8_t>& state, const PadState& pad, int count,
             std::vector<uint64_t>& hashes) {
    std::string error;
    if (!console.loadState(state, &error)) return false;
    console.setPads(pad, PadState{});
    hashes.clear();
    for (int i = 0; i < count; ++i) {
        console.runFrame();
        console.clearAudio();
        hashes.push_back(pictureHash(console.frame()));
    }
    return true;
}

}  // namespace

InputLagResult measureInputLag(ConsoleBase& console, const InputLagOptions& options) {
    InputLagResult result;
    const std::vector<InputLagOptions::Button> buttons = options.buttons.empty() ? defaultLagButtons() : options.buttons;
    const int maxFrames = std::max(1, options.maxFrames);
    const int phases = std::max(1, options.phases);
    for (const auto& b : buttons) result.buttonNames.push_back(b.name);
    result.buttonLag.assign(buttons.size(), -1);

    const bool drawing = console.drawing();
    console.setDrawing(true);
    std::vector<uint8_t> start;
    if (!console.saveState(start, true)) {
        console.setDrawing(drawing);
        return result;
    }
    result.ok = true;

    std::vector<uint8_t> phaseState = start;
    std::vector<uint64_t> rest, again, held;
    int sum = 0, reacted = 0;
    for (int p = 0; p < phases && result.ok; ++p) {
        if (p > 0) {
            // One frame later than the last phase, the pad at rest.
            std::string error;
            if (!console.loadState(phaseState, &error)) {
                result.ok = false;
                break;
            }
            console.setPads(PadState{}, PadState{});
            console.runFrame();
            console.clearAudio();
            if (!console.saveState(phaseState, true)) {
                result.ok = false;
                break;
            }
        }
        if (!runFrom(console, phaseState, PadState{}, maxFrames, rest) ||
            !runFrom(console, phaseState, PadState{}, maxFrames, again)) {
            result.ok = false;
            break;
        }
        if (rest != again) result.nondeterministic = true;
        int best = -1;
        std::string bestName;
        for (size_t b = 0; b < buttons.size(); ++b) {
            if (!runFrom(console, phaseState, buttons[b].pad, maxFrames, held)) {
                result.ok = false;
                break;
            }
            int lag = -1;
            for (int i = 0; i < maxFrames; ++i)
                if (held[i] != rest[i]) {
                    lag = i;
                    break;
                }
            if (lag < 0) continue;
            if (result.buttonLag[b] < 0 || lag < result.buttonLag[b]) result.buttonLag[b] = lag;
            if (best < 0 || lag < best) {
                best = lag;
                bestName = buttons[b].name;
            }
        }
        result.lag.push_back(best);
        result.fastestButton.push_back(bestName);
        if (best >= 0) {
            result.minLag = result.minLag < 0 ? best : std::min(result.minLag, best);
            result.maxLag = std::max(result.maxLag, best);
            sum += best;
            ++reacted;
        }
    }
    if (reacted > 0) result.averageLag = static_cast<double>(sum) / reacted;

    // Back where it was.
    std::string error;
    console.loadState(start, &error);
    console.setPads(PadState{}, PadState{});
    console.clearAudio();
    console.setDrawing(drawing);
    return result;
}

}  // namespace plum
