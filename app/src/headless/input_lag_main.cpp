// plumemu-lag: measures a game's input lag without a window (core/input_lag.h): the frames
// between holding a button and the first picture that shows it, from a savestate or after
// some frames, and what run-ahead costs on this computer for that console.
//
//   plumemu-lag <game> [--state file.state] [--frames N] [--press F:button[+button]]...
//               [--buttons up,a,...] [--phases N] [--max N] [--cost] [--csv]
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "core/input_lag.h"
#include "mcp/game_loader.h"
#include "mcp/pad_names.h"

namespace {

struct Press {
    int frame = 0;
    plum::PadState pad;
};

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::stringstream in(s);
    std::string part;
    while (std::getline(in, part, sep))
        if (!part.empty()) out.push_back(part);
    return out;
}

int usage() {
    std::fputs("usage: plumemu-lag <game> [options]\n"
               "  --state FILE      start from this savestate (plumemu's own, any slot)\n"
               "  --frames N        run N frames first (after the state, if any)\n"
               "  --press F:BTN     during those frames, hold BTN (a+b for two) for 8 frames from frame F\n"
               "  --buttons LIST    the buttons to try, comma separated (default: the cross, a b c x y l r start)\n"
               "  --phases N        measure from N frames in a row (default 6)\n"
               "  --max N           give up on a button after N frames (default 12)\n"
               "  --cost            also time a frame with run-ahead 0 to 4\n"
               "  --csv             one line: game,min,max,average,recommended run-ahead\n"
               "  --neogeo-bios F, --coleco-bios F, --vectrex-bios F, --5200-bios F, --system-card F\n",
               stderr);
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    std::string game, statePath;
    int warmup = 0;
    bool cost = false, csv = false;
    std::vector<Press> presses;
    plum::InputLagOptions options;
    plumemu::mcp::LoaderOptions loader;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto value = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--help" || a == "-h") return usage();
        else if (a == "--state") statePath = value();
        else if (a == "--frames") warmup = std::atoi(value().c_str());
        else if (a == "--phases") options.phases = std::atoi(value().c_str());
        else if (a == "--max") options.maxFrames = std::atoi(value().c_str());
        else if (a == "--cost") cost = true;
        else if (a == "--csv") csv = true;
        else if (a == "--neogeo-bios") loader.neoGeoBios = value();
        else if (a == "--coleco-bios") loader.colecoBios = value();
        else if (a == "--vectrex-bios") loader.vectrexBios = value();
        else if (a == "--5200-bios") loader.atari5200Bios = value();
        else if (a == "--system-card") loader.pceSystemCard = value();
        else if (a == "--press" || a == "--buttons") {
            const std::string v = value();
            std::string bad;
            if (a == "--press") {
                const size_t colon = v.find(':');
                Press p;
                p.frame = std::atoi(v.substr(0, colon).c_str());
                if (colon == std::string::npos || !plumemu::mcp::pressButtons(p.pad, split(v.substr(colon + 1), '+'), &bad)) {
                    std::fprintf(stderr, "--press %s: not a frame:button (%s)\n", v.c_str(), bad.c_str());
                    return 2;
                }
                presses.push_back(p);
            } else {
                for (const std::string& name : split(v, ',')) {
                    plum::InputLagOptions::Button b;
                    b.name = name;
                    if (!plumemu::mcp::pressButtons(b.pad, {name}, &bad)) {
                        std::fprintf(stderr, "--buttons: %s is not a button\n", name.c_str());
                        return 2;
                    }
                    options.buttons.push_back(b);
                }
            }
        } else if (a.compare(0, 2, "--") == 0) {
            std::fprintf(stderr, "unknown option %s\n", a.c_str());
            return usage();
        } else {
            game = a;
        }
    }
    if (game.empty()) return usage();

    std::string error;
    std::unique_ptr<plumemu::GameConsole> console = plumemu::mcp::openGameFile(game, loader, &error);
    if (!console) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    console->setSampleRate(44100);
    if (!statePath.empty()) {
        std::ifstream in(std::filesystem::u8path(statePath), std::ios::binary);
        const std::vector<uint8_t> state((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (state.empty() || !console->loadState(state, &error)) {
            std::fprintf(stderr, "%s: %s\n", statePath.c_str(), error.empty() ? "cannot read it" : error.c_str());
            return 1;
        }
    }
    for (int f = 0; f < warmup; ++f) {
        plum::PadState pad;
        for (const Press& p : presses)
            if (f >= p.frame && f < p.frame + 8) {
                // Presses that overlap are held together.
                for (bool plum::PadState::*b : {&plum::PadState::up, &plum::PadState::down, &plum::PadState::left,
                                                &plum::PadState::right, &plum::PadState::a, &plum::PadState::b,
                                                &plum::PadState::c, &plum::PadState::x, &plum::PadState::y,
                                                &plum::PadState::z, &plum::PadState::l, &plum::PadState::r,
                                                &plum::PadState::start, &plum::PadState::select, &plum::PadState::mode})
                    pad.*b = pad.*b || p.pad.*b;
            }
        console->setPads(pad, plum::PadState{});
        console->setDrawing(f + 1 == warmup);
        console->runFrame();
        console->clearSamples();
    }
    console->setDrawing(true);

    const plum::InputLagResult r = plum::measureInputLag(*console, options);
    const std::string name = std::filesystem::u8path(game).filename().u8string();
    if (!r.ok) {
        std::fprintf(stderr, "%s: the console could not save and load its state\n", name.c_str());
        return 1;
    }
    if (csv) {
        std::printf("%s,%d,%d,%.2f,%d%s\n", name.c_str(), r.minLag, r.maxLag, r.averageLag, r.recommendedRunAhead(),
                    r.nondeterministic ? ",nondeterministic" : "");
    } else {
        std::printf("%s (%s)\n", name.c_str(), plumemu::systemName(console->system()));
        for (size_t p = 0; p < r.lag.size(); ++p) {
            if (r.lag[p] < 0) std::printf("  phase %zu: no reaction in %d frames\n", p, options.maxFrames);
            else std::printf("  phase %zu: %d frame%s (%s)\n", p, r.lag[p], r.lag[p] == 1 ? "" : "s", r.fastestButton[p].c_str());
        }
        std::printf("  per button:");
        for (size_t b = 0; b < r.buttonNames.size(); ++b)
            if (r.buttonLag[b] >= 0) std::printf(" %s=%d", r.buttonNames[b].c_str(), r.buttonLag[b]);
        std::printf("\n");
        if (r.minLag < 0) std::printf("  nothing reacted: start from a moment where the game takes the pad (--state, --frames)\n");
        else
            std::printf("  lag: %d to %d frames (average %.2f); run-ahead that takes it away: %d\n", r.minLag, r.maxLag,
                        r.averageLag, r.recommendedRunAhead());
        if (r.nondeterministic) std::printf("  warning: the game did not run the same twice; the numbers may be off\n");
    }

    if (cost) {
        using Clock = std::chrono::steady_clock;
        const double budget = 1000.0 / console->refreshRate();
        for (int ahead = 0; ahead <= 4; ++ahead) {
            constexpr int kFrames = 120;
            const auto t0 = Clock::now();
            for (int f = 0; f < kFrames; ++f) {
                console->setDrawing(ahead == 0);
                console->runFrame();
                console->clearSamples();
                if (ahead > 0) console->runAhead(ahead);
            }
            const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count() / kFrames;
            std::printf("  run-ahead %d: %.2f ms a frame (%.0f%% of the %.1f ms there are)\n", ahead, ms, 100 * ms / budget, budget);
        }
        console->setDrawing(true);
    }
    return 0;
}
