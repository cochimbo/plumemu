// Runs jsmolka's Game Boy Advance tests (https://github.com/jsmolka/gba-tests) on plumnin's
// GBA and says which pass. They are not part of plumemu: clone that repository and give
// its folder.
//
//   gba-test-roms ROOT [--all]     the suite below; exit code 1 if one that should pass fails
//
// Each ROM runs its tests one after the other and stops at the first that fails: it then
// waits in a loop with that test's number in r12 (0 if all passed) and prints it. A test
// passes when the processor is in that loop (the same PC two frames running) with r12 = 0.
// They run with the BIOS plumemu stands in for, unless gba_bios.bin is next to them.
// The ppu folder's ROMs only draw (nothing to check), and unsafe's fail on hardware too.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "gba/gba.h"

using plumnin::GameBoyAdvance;

namespace {

struct Test {
    const char* path;
    bool expected = true;  // false: known to fail for now
};

const Test kTests[] = {
    {"arm/arm.gba"},
    {"thumb/thumb.gba"},
    {"memory/memory.gba"},
    {"bios/bios.gba"},
    {"nes/nes.gba"},
    {"save/none.gba"},
    {"save/sram.gba"},
    {"save/flash64.gba"},
    {"save/flash128.gba"},
    {"unsafe/unsafe.gba", false},
};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: gba-test-roms ROOT [--all]\n");
        return 2;
    }
    const std::filesystem::path root = std::filesystem::u8path(argv[1]);
    const bool all = argc > 2 && !std::strcmp(argv[2], "--all");
    const std::filesystem::path bios = root / "gba_bios.bin";
    if (std::filesystem::exists(bios)) GameBoyAdvance::setBiosFile(bios.string());
    int passed = 0, failed = 0, skipped = 0;
    for (const Test& t : kTests) {
        if (!t.expected && !all) {
            ++skipped;
            continue;
        }
        GameBoyAdvance gba;
        std::string error, detail;
        bool pass = false;
        if (!gba.loadRom((root / t.path).string(), &error)) {
            detail = error;
        } else {
            gba.setSampleRate(44100);
            uint32_t lastPc = 0;
            int still = 0;
            for (int f = 0; f < 600 && still < 2; ++f) {
                gba.runFrame();
                const uint32_t pc = gba.cpu().reg(15);
                still = pc == lastPc ? still + 1 : 0;
                lastPc = pc;
            }
            const uint32_t r12 = gba.cpu().reg(12);
            pass = still >= 2 && r12 == 0;
            char b[64];
            if (still < 2) std::snprintf(b, sizeof b, "never stopped (PC %08X)", lastPc);
            else std::snprintf(b, sizeof b, "test %u failed", r12);
            if (!pass) detail = b;
        }
        std::printf("%s %s%s%s\n", pass ? "ok  " : t.expected ? "FAIL" : "fail", t.path, detail.empty() ? "" : "  ",
                    detail.c_str());
        if (pass) ++passed;
        else if (t.expected) ++failed;
    }
    std::printf("%d passed, %d failed, %d known failures not run\n", passed, failed, skipped);
    return failed ? 1 : 0;
}
