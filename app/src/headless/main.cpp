// plumemu-headless: the emulator without a window, for tests, CI and reproducing bugs,
// for a game of any of plumemu's consoles. A Sega game runs as plumsg-headless ran it, a
// Nintendo one as plumnin-headless did, with the same options, and a PC Engine, WonderSwan
// or Atari 2600 game with the options they share (--help lists them all).
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

#include "../../../nintendo/src/headless/headless.h"
#include "../../../pcengine/src/headless/headless.h"
#include "../../../wonderswan/src/headless/headless.h"
#include "../../../atari/src/headless/headless.h"
#include "../../../neogeo/src/headless/headless.h"
#include "../../../ngpocket/src/headless/headless.h"
#include "../../../coleco/src/headless/headless.h"
#include "../../../msx/src/headless/headless.h"
#include "../../../virtualboy/src/headless/headless.h"
#include "../../../vectrex/src/headless/headless.h"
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
// the PC Engine's for a HuCard or its options; the WonderSwan's for a .ws or .wsc or its
// options; Atari's for a .a26; the Neo Geo's for a MAME set or --vgm-wav; the ColecoVision's for
// a .col; the MSX's for an MSX cartridge or its options; the Virtual Boy's for a .vb or --stereo;
// the Vectrex's for a .vec; else Sega's.
plumemu::Family familyOf(int argc, char** argv) {
    static const char* const kNintendoOnly[] = {"--system",    "--firmware", "--synth",  "--synth-chip",
                                                 "--rip-songs", "--spc",      "--zapper", "--super-scope"};
    // A Nintendo option goes to Nintendo's runner unless a game says otherwise (--rip-songs is
    // the Neo Geo's too).
    bool nintendoOption = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        for (const char* o : kNintendoOnly)
            if (a == o) nintendoOption = true;
        if (a == "--vgm-wav") return plumemu::Family::NeoGeo;
        if (a == "--turbografx" || a == "--multitap" || a == "--system-card") return plumemu::Family::PcEngine;
        if (a == "--mono" || a == "--color") return plumemu::Family::WonderSwan;
        if (a == "--aes" || a == "--mvs" || a == "--unibios") return plumemu::Family::NeoGeo;
        if (a == "--msx1" || a == "--msx2" || a == "--mapper") return plumemu::Family::Msx;
        if (a == "--stereo") return plumemu::Family::VirtualBoy;
        if (a.compare(0, 2, "--") == 0) continue;
        // (A file that is an option's value: --play-vgm's, --vgm's output...)
        const std::string before = i > 1 ? argv[i - 1] : "";
        if (before.compare(0, 2, "--") == 0 && before != "--quiet" && before != "--no-pad2" && before != "--six-button" &&
            before != "--no-sprite-limit" && before != "--pal" && before != "--zapper" && before != "--super-scope")
            continue;
        if (endsWith(a, ".vgm") || endsWith(a, ".vgz") || endsWith(a, ".spc")) return plumemu::Family::Nintendo;
        const plumemu::Family f = plumemu::familyOf(a);
        if (f != plumemu::Family::Sega) return f;
    }
    return nintendoOption ? plumemu::Family::Nintendo : plumemu::Family::Sega;
}

// A Neo Geo Pocket game, or its runner's own options: the Neo Geo Pocket's runner (it is
// in the Neo Geo's family, but a runner of its own).
bool neoGeoPocket(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--ngp-mono" || a == "--ngp-color") return true;
        if (a.compare(0, 2, "--") != 0 && plumemu::isNeoGeoPocketGame(a)) return true;
    }
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 2 && (std::strcmp(argv[1], "--help") == 0 || std::strcmp(argv[1], "-h") == 0)) {
        std::puts("usage: plumemu-headless <game> [options]\n\n"
                  "A Sega game (Mega Drive, 32X, Mega CD, Master System, Game Gear) takes the first\n"
                  "list of options, a Nintendo one (Game Boy, Game Boy Color, NES, Super Nintendo) the\n"
                  "second, a PC Engine one the third, a WonderSwan one the fourth, an Atari one the\n"
                  "fifth, a Neo Geo one the sixth, a Neo Geo Pocket one the seventh, a ColecoVision one\n"
                  "the eighth, an MSX one the ninth, a Virtual Boy one the tenth, a Vectrex one the\n"
                  "eleventh. --test-rom alone is\n"
                  "Sega's test program; with\n"
                  "--system, Nintendo's.\n\n"
                  "== Sega ==\n");
        std::fflush(stdout);
        plumsg::headlessMain(argc, argv);
        std::puts("\n== Nintendo ==\n");
        std::fflush(stdout);
        plumnin::headlessMain(argc, argv);
        std::puts("\n== PC Engine ==\n");
        std::fflush(stdout);
        plumpce::headlessMain(argc, argv);
        std::puts("\n== WonderSwan ==\n");
        std::fflush(stdout);
        plumws::headlessMain(argc, argv);
        std::puts("\n== Atari ==\n");
        std::fflush(stdout);
        plumatari::headlessMain(argc, argv);
        std::puts("\n== Neo Geo ==\n");
        std::fflush(stdout);
        plumneo::headlessMain(argc, argv);
        std::puts("\n== Neo Geo Pocket ==\n");
        std::fflush(stdout);
        plumngp::headlessMain(argc, argv);
        std::puts("\n== ColecoVision ==\n");
        std::fflush(stdout);
        plumcv::headlessMain(argc, argv);
        std::puts("\n== MSX ==\n");
        std::fflush(stdout);
        plummsx::headlessMain(argc, argv);
        std::puts("\n== Virtual Boy ==\n");
        std::fflush(stdout);
        plumvb::headlessMain(argc, argv);
        std::puts("\n== Vectrex ==\n");
        std::fflush(stdout);
        return plumvec::headlessMain(argc, argv);
    }
    if (neoGeoPocket(argc, argv)) {
        plumemu::setFamily(plumemu::Family::NeoGeo);
        return plumngp::headlessMain(argc, argv);
    }
    const plumemu::Family f = familyOf(argc, argv);
    plumemu::setFamily(f);
    switch (f) {
        case plumemu::Family::Nintendo: return plumnin::headlessMain(argc, argv);
        case plumemu::Family::PcEngine: return plumpce::headlessMain(argc, argv);
        case plumemu::Family::WonderSwan: return plumws::headlessMain(argc, argv);
        case plumemu::Family::Atari: return plumatari::headlessMain(argc, argv);
        case plumemu::Family::NeoGeo: return plumneo::headlessMain(argc, argv);
        case plumemu::Family::Coleco: return plumcv::headlessMain(argc, argv);
        case plumemu::Family::Msx: return plummsx::headlessMain(argc, argv);
        case plumemu::Family::VirtualBoy: return plumvb::headlessMain(argc, argv);
        case plumemu::Family::Vectrex: return plumvec::headlessMain(argc, argv);
        default: return plumsg::headlessMain(argc, argv);
    }
}
