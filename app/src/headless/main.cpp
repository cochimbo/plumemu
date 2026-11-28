// plumemu-headless: the emulator without a window, for tests, CI and reproducing bugs,
// for a game of any of plumemu's consoles. A Sega game runs as plumsg-headless ran it and
// a Nintendo one as plumnin-headless did, with the same options (--help lists both).
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

#include "../../../nintendo/src/headless/headless.h"
#include "../../../sega/src/headless/headless.h"
#include "../core/system.h"

namespace {

bool endsWith(const std::string& s, const char* end) {
    const size_t n = std::strlen(end);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (std::tolower(static_cast<unsigned char>(s[s.size() - n + i])) != end[i]) return false;
    return true;
}

// Nintendo's runner for its options (--system for its test pattern, --synth...), a
// Nintendo cartridge, or a .vgm, .vgz or .spc to play (Sega's plays one with --play-vgm);
// else Sega's.
plumemu::Family familyOf(int argc, char** argv) {
    static const char* const kNintendoOnly[] = {"--system",    "--firmware", "--synth",  "--synth-chip",
                                                 "--rip-songs", "--spc",      "--zapper", "--super-scope"};
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        for (const char* o : kNintendoOnly)
            if (a == o) return plumemu::Family::Nintendo;
        if (a.compare(0, 2, "--") == 0) continue;
        // (A file that is an option's value: --play-vgm's, --vgm's output...)
        const std::string before = i > 1 ? argv[i - 1] : "";
        if (before.compare(0, 2, "--") == 0 && before != "--quiet" && before != "--no-pad2" && before != "--six-button" &&
            before != "--no-sprite-limit" && before != "--pal" && before != "--zapper" && before != "--super-scope")
            continue;
        if (endsWith(a, ".vgm") || endsWith(a, ".vgz") || endsWith(a, ".spc")) return plumemu::Family::Nintendo;
        if (plumemu::familyOf(a) == plumemu::Family::Nintendo) return plumemu::Family::Nintendo;
    }
    return plumemu::Family::Sega;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 2 && (std::strcmp(argv[1], "--help") == 0 || std::strcmp(argv[1], "-h") == 0)) {
        std::puts("usage: plumemu-headless <game> [options]\n\n"
                  "A Sega game (Mega Drive, 32X, Mega CD, Master System, Game Gear) takes the first\n"
                  "list of options, a Nintendo one (Game Boy, Game Boy Color, NES, Super Nintendo) the\n"
                  "second. --test-rom alone is Sega's test program; with --system, Nintendo's.\n\n"
                  "== Sega ==\n");
        std::fflush(stdout);
        plumsg::headlessMain(argc, argv);
        std::puts("\n== Nintendo ==\n");
        std::fflush(stdout);
        return plumnin::headlessMain(argc, argv);
    }
    const plumemu::Family f = familyOf(argc, argv);
    plumemu::setFamily(f);
    return f == plumemu::Family::Nintendo ? plumnin::headlessMain(argc, argv) : plumsg::headlessMain(argc, argv);
}
