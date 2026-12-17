// Runs the Game Boy test ROMs (https://github.com/c-sp/game-boy-test-roms) on plumnin's
// Game Boy and says which pass. They are not part of plumnin: download a release and
// give its folder.
//
//   gb-test-roms ROOT              the suite below; exit code 1 if one that should pass fails
//   gb-test-roms ROOT --all        also the ones not expected to pass yet
//   gb-test-roms --run ROM [--frames N] [--png OUT] [--ref PNG] [--peek ADDR]   one ROM, to look at it
//
// A test passes in one of three ways, depending on how it reports:
//   serial     blargg's: "Passed" sent through the link cable (or in the cartridge RAM)
//   mooneye    LD B,B with the Fibonacci numbers 3 5 8 13 21 34 in B C D E H L (mooneye,
//              SameSuite, age and Mealybug Tearoom's DMA ones)
//   screen     the picture after a number of frames is the reference PNG; or, for those
//              that end with LD B,B (Mealybug Tearoom's PPU ones, age's m3-*), the picture
//              once there
//   micro      gbmicrotest's: 01 at FF82 (FF on failure)
//   gambatte   Gambatte's 3500 tests: the expected result is in the file name ("_out3" is
//              the digit 3 drawn in the corner, "_outaudio1" sound, "_outaudio0" silence)
//              or a picture next to it; each is run for 16 frames. Only the model the
//              cartridge's header picks is run (the Color for the .gbc ones, which is
//              nearly all of them), so the original Game Boy's expectations of those
//              are not checked. The ones that do not pass yet are listed in
//              gb_gambatte_known_failures.txt (a path below ROOT per line); --all runs them.
//
// The folders' tests are found by name, and only those for the models plumnin is run as:
// the original Game Boy (DMG, CPU revision C) for a cartridge without the Color's flag,
// the Color (CGB, CPU revision E) for one with it. A Game Boy game on the Color (its
// compatibility mode, "ncm" in age's names) is not emulated, so those are left out.

#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include "stb_image_write.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include "gb/gb.h"

using plumnin::ConsoleSystem;
using plumnin::GameBoy;

namespace {

enum class Kind { Serial, Mooneye, Screen, ScreenAtEnd, Micro };

struct Test {
    const char* path;
    Kind kind;
    int frames;
    const char* reference = nullptr;  // for Screen, relative to ROOT
    bool expected = true;             // false: known to fail for now
};

const std::array<uint32_t, 4> kGreys{0xFFFFFFFFu, 0xFFAAAAAAu, 0xFF555555u, 0xFF000000u};

struct Result {
    bool pass = false;
    std::string detail;
};

std::unique_ptr<GameBoy> load(const std::string& path, std::string* error) {
    auto gb = std::make_unique<GameBoy>();
    if (!gb->loadRom(path, error)) return nullptr;
    gb->setDmgPalette(kGreys);
    gb->setSampleRate(44100);
    return gb;
}

bool comparePng(const GameBoy& gb, const std::string& ref, std::string* detail) {
    int w = 0, h = 0, n = 0;
    unsigned char* px = stbi_load(ref.c_str(), &w, &h, &n, 3);
    if (!px) {
        *detail = "no reference " + ref;
        return false;
    }
    const auto& f = gb.frame();
    int wrong = 0, firstX = -1, firstY = -1;
    if (w != f.width || h != f.height) {
        *detail = "reference is " + std::to_string(w) + "x" + std::to_string(h);
        stbi_image_free(px);
        return false;
    }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const unsigned char* p = px + (y * w + x) * 3;
            const uint32_t want = static_cast<uint32_t>(p[0]) << 16 | static_cast<uint32_t>(p[1]) << 8 | p[2];
            if ((f.pixel(x, y) & 0xFFFFFF) != want) {
                if (!wrong++) firstX = x, firstY = y;
            }
        }
    stbi_image_free(px);
    if (wrong) {
        char b[96];
        std::snprintf(b, sizeof b, "%d pixels differ, first at %d,%d", wrong, firstX, firstY);
        *detail = b;
    }
    return !wrong;
}

void writePng(const GameBoy& gb, const std::string& out) {
    const auto& f = gb.frame();
    std::vector<unsigned char> rgb(static_cast<size_t>(f.width) * f.height * 3);
    for (int y = 0; y < f.height; ++y)
        for (int x = 0; x < f.width; ++x) {
            const uint32_t c = f.pixel(x, y);
            unsigned char* p = &rgb[(static_cast<size_t>(y) * f.width + x) * 3];
            p[0] = static_cast<unsigned char>(c >> 16), p[1] = static_cast<unsigned char>(c >> 8),
            p[2] = static_cast<unsigned char>(c);
        }
    stbi_write_png(out.c_str(), f.width, f.height, 3, rgb.data(), f.width * 3);
}

// blargg's tests with cartridge RAM also leave their result there: A001-A003 hold
// DE B0 61 once it is valid, A000 is 80 while running and then the result code.
bool blarggRamDone(const GameBoy& gb, int* code, std::string* text) {
    if (gb.peek(0xA001) != 0xDE || gb.peek(0xA002) != 0xB0 || gb.peek(0xA003) != 0x61) return false;
    const uint8_t status = gb.peek(0xA000);
    if (status == 0x80) return false;
    *code = status;
    text->clear();
    for (uint16_t a = 0xA004; a < 0xB000 && gb.peek(a); ++a) text->push_back(static_cast<char>(gb.peek(a)));
    return true;
}

Result run(const std::string& rom, Kind kind, int frames, const std::string& ref) {
    Result r;
    std::string error;
    auto gb = load(rom, &error);
    if (!gb) {
        r.detail = error;
        return r;
    }
    for (int i = 0; i < frames; ++i) {
        gb->runFrame();
        gb->audio().clearSamples();
        if (kind == Kind::Serial) {
            const std::string& s = gb->serialOutput();
            if (s.find("Passed") != std::string::npos) return {true, ""};
            if (s.find("Failed") != std::string::npos) break;
            int code = 0;
            std::string text;
            if (blarggRamDone(*gb, &code, &text)) {
                if (code == 0) return {true, ""};
                r.detail = text;
                return r;
            }
        } else if (kind == Kind::Micro) {
            const uint8_t v = gb->peek(0xFF82);
            if (v == 0x01 || v == 0xFF) {
                r.pass = v == 0x01;
                if (!r.pass) {
                    char b[64];
                    std::snprintf(b, sizeof b, "got %02X, expected %02X", gb->peek(0xFF80), gb->peek(0xFF81));
                    r.detail = b;
                }
                return r;
            }
        } else if (kind == Kind::ScreenAtEnd && gb->hitBreakpoint()) {
            // The frame being drawn when it stopped: one more, so it is all there.
            gb->runFrame();
            gb->audio().clearSamples();
            r.pass = comparePng(*gb, ref, &r.detail);
            return r;
        } else if (kind == Kind::Mooneye && gb->hitBreakpoint()) {
            // A few more instructions' worth: the test sets the registers just before.
            const auto regs = gb->registers();
            const bool ok = regs[1] == 0x0305 && regs[2] == 0x080D && regs[3] == 0x1522;
            if (!ok) {
                char b[64];
                std::snprintf(b, sizeof b, "BC=%04X DE=%04X HL=%04X", regs[1], regs[2], regs[3]);
                r.detail = b;
            }
            r.pass = ok;
            return r;
        }
    }
    if (kind == Kind::Serial) {
        r.detail = gb->serialOutput();
        while (!r.detail.empty() && (r.detail.back() == '\n' || r.detail.back() == ' ')) r.detail.pop_back();
        for (auto& c : r.detail)
            if (c == '\n') c = ' ';
        if (r.detail.empty()) r.detail = "no result";
    } else if (kind == Kind::Mooneye || kind == Kind::ScreenAtEnd) {
        r.detail = "never reached LD B,B";
    } else if (kind == Kind::Micro) {
        r.detail = "no result at FF82";
    } else {
        r.pass = comparePng(*gb, ref, &r.detail);
    }
    return r;
}

// clang-format off
const Test kTests[] = {
    {"blargg/cpu_instrs/cpu_instrs.gb", Kind::Serial, 4000},
    {"blargg/instr_timing/instr_timing.gb", Kind::Serial, 300},
    {"blargg/mem_timing/mem_timing.gb", Kind::Serial, 300},
    {"blargg/mem_timing-2/mem_timing.gb", Kind::Serial, 300},
    {"blargg/halt_bug.gb", Kind::Screen, 200, "blargg/halt_bug-dmg-cgb.png"},
    {"blargg/dmg_sound/dmg_sound.gb", Kind::Serial, 3000},
    {"blargg/cgb_sound/cgb_sound.gb", Kind::Serial, 3000},
    {"blargg/interrupt_time/interrupt_time.gb", Kind::Screen, 300, "blargg/interrupt_time/interrupt_time-cgb.png"},
    {"dmg-acid2/dmg-acid2.gb", Kind::Screen, 60, "dmg-acid2/dmg-acid2-dmg.png"},
    {"cgb-acid2/cgb-acid2.gbc", Kind::Screen, 60, "cgb-acid2/cgb-acid2.png"},
    // blargg's OAM bug (the corruption of sprite memory by 16-bit increments in mode 2).
    {"blargg/oam_bug/rom_singles/1-lcd_sync.gb", Kind::Serial, 3000},
    {"blargg/oam_bug/rom_singles/2-causes.gb", Kind::Serial, 3000, nullptr, false},
    {"blargg/oam_bug/rom_singles/3-non_causes.gb", Kind::Serial, 3000},
    {"blargg/oam_bug/rom_singles/4-scanline_timing.gb", Kind::Serial, 3000, nullptr, false},
    {"blargg/oam_bug/rom_singles/5-timing_bug.gb", Kind::Serial, 3000, nullptr, false},
    {"blargg/oam_bug/rom_singles/6-timing_no_bug.gb", Kind::Serial, 3000},
    {"blargg/oam_bug/rom_singles/7-timing_effect.gb", Kind::Serial, 3000, nullptr, false},
    {"blargg/oam_bug/rom_singles/8-instr_effect.gb", Kind::Serial, 3000, nullptr, false},
    // Picture tests, each beside the picture a correct Game Boy draws.
    {"bully/bully.gb", Kind::Screen, 60, "bully/bully.png", false},
    {"strikethrough/strikethrough.gb", Kind::Screen, 60, "strikethrough/strikethrough-dmg.png", false},
    {"turtle-tests/window_y_trigger/window_y_trigger.gb", Kind::Screen, 40, "turtle-tests/window_y_trigger/window_y_trigger.png"},
    {"turtle-tests/window_y_trigger_wx_offscreen/window_y_trigger_wx_offscreen.gb", Kind::Screen, 40,
     "turtle-tests/window_y_trigger_wx_offscreen/window_y_trigger_wx_offscreen.png"},
    {"mbc3-tester/mbc3-tester.gb", Kind::Screen, 60, "mbc3-tester/mbc3-tester-dmg.png"},
    {"cgb-acid-hell/cgb-acid-hell.gbc", Kind::Screen, 60, "cgb-acid-hell/cgb-acid-hell.png", false},
    {"little-things-gb/firstwhite.gb", Kind::Screen, 60, "little-things-gb/firstwhite-dmg-cgb.png", false},
    {"scribbltests/lycscy/lycscy.gb", Kind::Screen, 20, "scribbltests/lycscy/lycscy-cgb-dmg.png"},
    {"scribbltests/lycscx/lycscx.gb", Kind::Screen, 20, "scribbltests/lycscx/lycscx-cgb-dmg.png"},
    {"scribbltests/scxly/scxly.gb", Kind::Screen, 20, "scribbltests/scxly/scxly-dmg.png"},
    {"scribbltests/palettely/palettely.gb", Kind::Screen, 20, "scribbltests/palettely/palettely-dmg.png"},
    {"scribbltests/statcount/statcount-auto.gb", Kind::Screen, 280, "scribbltests/statcount/statcount_auto-cgb-dmg.png"},
};

// The folders whose tests are found by name. A ROM that ends with LD B,B and has a
// picture for this model next to it is compared with that (ScreenAtEnd); the rest of an
// LD B,B folder is checked by the registers.
struct Folder {
    const char* path;
    Kind kind;
    int frames;
};
const Folder kFolders[] = {
    {"mooneye-test-suite/acceptance", Kind::Mooneye, 600},
    {"mooneye-test-suite/emulator-only", Kind::Mooneye, 600},
    {"mooneye-test-suite/misc", Kind::Mooneye, 600},
    {"same-suite", Kind::Mooneye, 600},
    {"age-test-roms", Kind::Mooneye, 600},
    {"mealybug-tearoom-tests/ppu", Kind::ScreenAtEnd, 600},
    {"mealybug-tearoom-tests/dma", Kind::Mooneye, 600},
    // is_if_set_during_ime0 needs about 380 ms; the rest end in two frames.
    {"gbmicrotest", Kind::Micro, 30},
};

// Those that do not pass yet: run only with --all, and not counted as failures. Each is
// a path below ROOT.
const char* const kKnownFailures[] = {
    // SameSuite: the sound channels to the cycle, the HDMA and EI before HALT.
    "same-suite/apu/channel_1/channel_1_align.gb",
    "same-suite/apu/channel_1/channel_1_align_cpu.gb",
    "same-suite/apu/channel_1/channel_1_delay.gb",
    "same-suite/apu/channel_1/channel_1_duty.gb",
    "same-suite/apu/channel_1/channel_1_duty_delay.gb",
    "same-suite/apu/channel_1/channel_1_freq_change.gb",
    "same-suite/apu/channel_1/channel_1_freq_change_timing-cgbDE.gb",
    "same-suite/apu/channel_1/channel_1_nrx2_glitch.gb",
    "same-suite/apu/channel_1/channel_1_nrx2_speed_change.gb",
    "same-suite/apu/channel_1/channel_1_restart.gb",
    "same-suite/apu/channel_1/channel_1_restart_nrx2_glitch.gb",
    "same-suite/apu/channel_1/channel_1_stop_div.gb",
    "same-suite/apu/channel_1/channel_1_stop_restart.gb",
    "same-suite/apu/channel_1/channel_1_sweep.gb",
    "same-suite/apu/channel_1/channel_1_sweep_restart.gb",
    "same-suite/apu/channel_1/channel_1_sweep_restart_2.gb",
    "same-suite/apu/channel_1/channel_1_volume.gb",
    "same-suite/apu/channel_1/channel_1_volume_div.gb",
    "same-suite/apu/channel_2/channel_2_align.gb",
    "same-suite/apu/channel_2/channel_2_align_cpu.gb",
    "same-suite/apu/channel_2/channel_2_delay.gb",
    "same-suite/apu/channel_2/channel_2_duty.gb",
    "same-suite/apu/channel_2/channel_2_duty_delay.gb",
    "same-suite/apu/channel_2/channel_2_freq_change.gb",
    "same-suite/apu/channel_2/channel_2_nrx2_glitch.gb",
    "same-suite/apu/channel_2/channel_2_nrx2_speed_change.gb",
    "same-suite/apu/channel_2/channel_2_restart.gb",
    "same-suite/apu/channel_2/channel_2_restart_nrx2_glitch.gb",
    "same-suite/apu/channel_2/channel_2_stop_div.gb",
    "same-suite/apu/channel_2/channel_2_stop_restart.gb",
    "same-suite/apu/channel_2/channel_2_volume.gb",
    "same-suite/apu/channel_2/channel_2_volume_div.gb",
    "same-suite/apu/channel_4/channel_4_align.gb",
    "same-suite/apu/channel_4/channel_4_delay.gb",
    "same-suite/apu/channel_4/channel_4_equivalent_frequencies.gb",
    "same-suite/apu/channel_4/channel_4_freq_change.gb",
    "same-suite/apu/channel_4/channel_4_frequency_alignment.gb",
    "same-suite/apu/channel_4/channel_4_lfsr_7_15.gb",
    "same-suite/apu/channel_4/channel_4_lfsr_restart.gb",
    "same-suite/apu/channel_4/channel_4_lfsr_restart_fast.gb",
    "same-suite/apu/div_trigger_volume_10.gb",
    "same-suite/apu/div_write_trigger_10.gb",
    "same-suite/apu/div_write_trigger_volume_10.gb",
    "same-suite/dma/gdma_addr_mask.gb",
    "same-suite/dma/hdma_lcd_off.gb",
    "same-suite/dma/hdma_mode0.gb",
    "same-suite/interrupt/ei_delay_halt.gb",
    // age: the PPU's modes and LY to the cycle, the speed switch, mode 3 pictures.
    "age-test-roms/halt/ei-halt-dmgC-cgbBCE.gb",
    "age-test-roms/halt/halt-m0-interrupt-dmgC-cgbBCE.gb",
    "age-test-roms/lcd-align-ly/lcd-align-ly-cgbE.gb",
    "age-test-roms/ly/ly-cgbE.gb",
    "age-test-roms/m3-bg-bgp/m3-bg-bgp.gb",
    "age-test-roms/m3-bg-lcdc/m3-bg-lcdc-ds.gb",
    "age-test-roms/m3-bg-lcdc/m3-bg-lcdc-nocgb.gb",
    "age-test-roms/m3-bg-lcdc/m3-bg-lcdc.gb",
    "age-test-roms/m3-bg-scx/m3-bg-scx-ds.gb",
    "age-test-roms/m3-bg-scx/m3-bg-scx-nocgb.gb",
    "age-test-roms/m3-bg-scx/m3-bg-scx.gb",
    "age-test-roms/oam/oam-read-cgbE.gb",
    "age-test-roms/oam/oam-write-cgbBCE.gb",
    "age-test-roms/speed-switch/caution/spsw-interrupts-cgbE.gb",
    "age-test-roms/speed-switch/spsw-ch2-lc-delay-cgbBCE.gb",
    "age-test-roms/speed-switch/spsw-mode0-cgbBCE.gb",
    "age-test-roms/speed-switch/spsw-stop-prefetch-cgbBCE.gb",
    "age-test-roms/speed-switch/spsw-tima-cgbE.gb",
    "age-test-roms/stat-interrupt/stat-int-dmgC-cgbBCE.gb",
    "age-test-roms/stat-mode/stat-mode-cgbE.gb",
    "age-test-roms/stat-mode/stat-mode-ds-cgbBCE.gb",
    "age-test-roms/stat-mode-sprites/stat-mode-sprites-dmgC-cgbBCE.gb",
    "age-test-roms/stat-mode-sprites/stat-mode-sprites-ds-cgbBCE.gb",
    "age-test-roms/stat-mode-window/stat-mode-window-cgbBCE.gb",
    "age-test-roms/stat-mode-window/stat-mode-window-dmgC.gb",
    "age-test-roms/stat-mode-window/stat-mode-window-ds-cgbBCE.gb",
    "age-test-roms/vram/vram-read-cgbBCE.gb",
    // Mealybug Tearoom: registers changed in the middle of mode 3 (no pixel FIFO yet).
    "mealybug-tearoom-tests/ppu/m3_bgp_change.gb",
    "mealybug-tearoom-tests/ppu/m3_bgp_change_sprites.gb",
    "mealybug-tearoom-tests/ppu/m3_lcdc_bg_en_change.gb",
    "mealybug-tearoom-tests/ppu/m3_lcdc_bg_map_change.gb",
    "mealybug-tearoom-tests/ppu/m3_lcdc_obj_en_change.gb",
    "mealybug-tearoom-tests/ppu/m3_lcdc_obj_en_change_variant.gb",
    "mealybug-tearoom-tests/ppu/m3_lcdc_obj_size_change.gb",
    "mealybug-tearoom-tests/ppu/m3_lcdc_obj_size_change_scx.gb",
    "mealybug-tearoom-tests/ppu/m3_lcdc_tile_sel_change.gb",
    "mealybug-tearoom-tests/ppu/m3_lcdc_tile_sel_win_change.gb",
    "mealybug-tearoom-tests/ppu/m3_lcdc_win_en_change_multiple.gb",
    "mealybug-tearoom-tests/ppu/m3_lcdc_win_en_change_multiple_wx.gb",
    "mealybug-tearoom-tests/ppu/m3_lcdc_win_map_change.gb",
    "mealybug-tearoom-tests/ppu/m3_obp0_change.gb",
    "mealybug-tearoom-tests/ppu/m3_scx_high_5_bits.gb",
    "mealybug-tearoom-tests/ppu/m3_scx_low_3_bits.gb",
    "mealybug-tearoom-tests/ppu/m3_scy_change.gb",
    "mealybug-tearoom-tests/ppu/m3_window_timing.gb",
    "mealybug-tearoom-tests/ppu/m3_window_timing_wx_0.gb",
    "mealybug-tearoom-tests/ppu/m3_wx_4_change.gb",
    "mealybug-tearoom-tests/ppu/m3_wx_4_change_sprites.gb",
    "mealybug-tearoom-tests/ppu/m3_wx_5_change.gb",
    "mealybug-tearoom-tests/ppu/m3_wx_6_change.gb",
    "mealybug-tearoom-tests/dma/hdma_timing-C.gb",
    // gbmicrotest: interrupt and STAT timing to the dot, the state at power on; a few
    // are not tests (no result at FF82: minimal, temp, the testbenches...).
    "gbmicrotest/000-oam_lock.gb",
    "gbmicrotest/000-write_to_x8000.gb",
    "gbmicrotest/001-vram_unlocked.gb",
    "gbmicrotest/002-vram_locked.gb",
    "gbmicrotest/004-tima_boot_phase.gb",
    "gbmicrotest/004-tima_cycle_timer.gb",
    "gbmicrotest/007-lcd_on_stat.gb",
    "gbmicrotest/400-dma.gb",
    "gbmicrotest/500-scx-timing.gb",
    "gbmicrotest/800-ppu-latch-scx.gb",
    "gbmicrotest/801-ppu-latch-scy.gb",
    "gbmicrotest/802-ppu-latch-tileselect.gb",
    "gbmicrotest/803-ppu-latch-bgdisplay.gb",
    "gbmicrotest/audio_testbench.gb",
    "gbmicrotest/cpu_bus_1.gb",
    "gbmicrotest/dma_basic.gb",
    "gbmicrotest/flood_vram.gb",
    "gbmicrotest/halt_op_dupe_delay.gb",
    "gbmicrotest/hblank_int_if_a.gb",
    "gbmicrotest/hblank_int_scx0_if_a.gb",
    "gbmicrotest/hblank_int_scx0_if_b.gb",
    "gbmicrotest/hblank_int_scx0_if_c.gb",
    "gbmicrotest/hblank_int_scx1.gb",
    "gbmicrotest/hblank_int_scx1_if_a.gb",
    "gbmicrotest/hblank_int_scx1_if_b.gb",
    "gbmicrotest/hblank_int_scx1_if_c.gb",
    "gbmicrotest/hblank_int_scx1_nops_b.gb",
    "gbmicrotest/hblank_int_scx2.gb",
    "gbmicrotest/hblank_int_scx2_if_a.gb",
    "gbmicrotest/hblank_int_scx2_if_b.gb",
    "gbmicrotest/hblank_int_scx2_if_c.gb",
    "gbmicrotest/hblank_int_scx2_nops_b.gb",
    "gbmicrotest/hblank_int_scx3_if_a.gb",
    "gbmicrotest/hblank_int_scx3_if_b.gb",
    "gbmicrotest/hblank_int_scx3_if_c.gb",
    "gbmicrotest/hblank_int_scx3_nops_b.gb",
    "gbmicrotest/hblank_int_scx4_if_a.gb",
    "gbmicrotest/hblank_int_scx4_if_b.gb",
    "gbmicrotest/hblank_int_scx4_if_c.gb",
    "gbmicrotest/hblank_int_scx4_nops_b.gb",
    "gbmicrotest/hblank_int_scx5.gb",
    "gbmicrotest/hblank_int_scx5_if_a.gb",
    "gbmicrotest/hblank_int_scx5_if_b.gb",
    "gbmicrotest/hblank_int_scx5_if_c.gb",
    "gbmicrotest/hblank_int_scx5_nops_b.gb",
    "gbmicrotest/hblank_int_scx6.gb",
    "gbmicrotest/hblank_int_scx6_if_a.gb",
    "gbmicrotest/hblank_int_scx6_if_b.gb",
    "gbmicrotest/hblank_int_scx6_if_c.gb",
    "gbmicrotest/hblank_int_scx6_nops_b.gb",
    "gbmicrotest/hblank_int_scx7_if_a.gb",
    "gbmicrotest/hblank_int_scx7_if_b.gb",
    "gbmicrotest/hblank_int_scx7_if_c.gb",
    "gbmicrotest/hblank_int_scx7_nops_b.gb",
    "gbmicrotest/hblank_scx3_if_b.gb",
    "gbmicrotest/int_hblank_halt_scx0.gb",
    "gbmicrotest/int_hblank_halt_scx3.gb",
    "gbmicrotest/int_hblank_halt_scx4.gb",
    "gbmicrotest/int_hblank_halt_scx7.gb",
    "gbmicrotest/int_oam_incs.gb",
    "gbmicrotest/int_oam_nops.gb",
    "gbmicrotest/int_timer_halt.gb",
    "gbmicrotest/int_timer_halt_div_b.gb",
    "gbmicrotest/lcdon_to_oam_int_l0.gb",
    "gbmicrotest/lcdon_to_oam_int_l1.gb",
    "gbmicrotest/lcdon_to_oam_int_l2.gb",
    "gbmicrotest/lcdon_to_stat1_a.gb",
    "gbmicrotest/lcdon_to_stat1_d.gb",
    "gbmicrotest/lcdon_write_timing.gb",
    "gbmicrotest/line_144_oam_int_b.gb",
    "gbmicrotest/line_144_oam_int_c.gb",
    "gbmicrotest/line_144_oam_int_d.gb",
    "gbmicrotest/line_153_lyc0_int_inc_sled.gb",
    "gbmicrotest/line_153_lyc0_stat_timing_b.gb",
    "gbmicrotest/line_153_lyc0_stat_timing_c.gb",
    "gbmicrotest/line_153_lyc0_stat_timing_f.gb",
    "gbmicrotest/line_153_lyc153_stat_timing_a.gb",
    "gbmicrotest/line_153_lyc153_stat_timing_b.gb",
    "gbmicrotest/line_153_lyc153_stat_timing_e.gb",
    "gbmicrotest/line_153_lyc_a.gb",
    "gbmicrotest/line_153_lyc_b.gb",
    "gbmicrotest/line_153_lyc_int_b.gb",
    "gbmicrotest/line_65_ly.gb",
    "gbmicrotest/ly_while_lcd_off.gb",
    "gbmicrotest/lyc1_int_if_edge_a.gb",
    "gbmicrotest/lyc1_int_if_edge_c.gb",
    "gbmicrotest/minimal.gb",
    "gbmicrotest/mode2_stat_int_to_oam_unlock.gb",
    "gbmicrotest/oam_int_halt_a.gb",
    "gbmicrotest/oam_int_halt_b.gb",
    "gbmicrotest/oam_int_if_level_d.gb",
    "gbmicrotest/oam_int_inc_sled.gb",
    "gbmicrotest/oam_int_nops_a.gb",
    "gbmicrotest/oam_int_nops_b.gb",
    "gbmicrotest/oam_sprite_trashing.gb",
    "gbmicrotest/poweron.gb",
    "gbmicrotest/poweron_ly_119.gb",
    "gbmicrotest/poweron_ly_233.gb",
    "gbmicrotest/poweron_oam_000.gb",
    "gbmicrotest/poweron_oam_005.gb",
    "gbmicrotest/poweron_oam_069.gb",
    "gbmicrotest/poweron_oam_119.gb",
    "gbmicrotest/poweron_oam_183.gb",
    "gbmicrotest/poweron_oam_233.gb",
    "gbmicrotest/poweron_stat_000.gb",
    "gbmicrotest/poweron_stat_005.gb",
    "gbmicrotest/poweron_stat_006.gb",
    "gbmicrotest/poweron_stat_026.gb",
    "gbmicrotest/poweron_stat_069.gb",
    "gbmicrotest/poweron_stat_119.gb",
    "gbmicrotest/poweron_stat_120.gb",
    "gbmicrotest/poweron_stat_140.gb",
    "gbmicrotest/poweron_stat_183.gb",
    "gbmicrotest/poweron_stat_234.gb",
    "gbmicrotest/poweron_vram_025.gb",
    "gbmicrotest/poweron_vram_069.gb",
    "gbmicrotest/poweron_vram_139.gb",
    "gbmicrotest/poweron_vram_183.gb",
    "gbmicrotest/ppu_scx_vs_bgp.gb",
    "gbmicrotest/ppu_sprite_testbench.gb",
    "gbmicrotest/ppu_spritex_vs_scx.gb",
    "gbmicrotest/ppu_win_vs_wx.gb",
    "gbmicrotest/ppu_wx_early.gb",
    "gbmicrotest/stat_write_glitch_l0_a.gb",
    "gbmicrotest/stat_write_glitch_l0_b.gb",
    "gbmicrotest/stat_write_glitch_l143_c.gb",
    "gbmicrotest/stat_write_glitch_l154_a.gb",
    "gbmicrotest/stat_write_glitch_l154_b.gb",
    "gbmicrotest/stat_write_glitch_l154_d.gb",
    "gbmicrotest/stat_write_glitch_l1_c.gb",
    "gbmicrotest/temp.gb",
    "gbmicrotest/toggle_lcdc.gb",
    "gbmicrotest/vblank2_int_if_a.gb",
    "gbmicrotest/vblank2_int_if_c.gb",
    "gbmicrotest/vblank_int_if_a.gb",
    "gbmicrotest/vblank_int_if_c.gb",
    "gbmicrotest/wave_write_to_0xC003.gb",
};
// clang-format on

bool knownFailure(const std::string& path) {
    for (const char* f : kKnownFailures)
        if (f && path == f) return true;
    return false;
}

// The models a test is for, from the tags in its name ("boot_regs-dmgABC", "ly-dmgC-cgbBC",
// "hdma_timing-C", "channel_1_extra_length_clocking-cgb0B"): true if one of them is the
// one plumnin is run as for it (DMG revision C, or CGB revision E). A name without tags
// is for every model.
bool forThisModel(const std::string& base, bool color) {
    bool tagged = false, here = false;
    size_t start = base.find('-');
    while (start != std::string::npos) {
        const size_t end = base.find('-', start + 1);
        const std::string tag = base.substr(start + 1, end == std::string::npos ? std::string::npos : end - start - 1);
        start = end;
        auto revisions = [&](size_t from, const char* ours) {
            // "dmgABC", "cgb0B": the letters after the model; none means every revision.
            std::string letters;
            for (size_t i = from; i < tag.size() && (std::isupper(static_cast<unsigned char>(tag[i])) || std::isdigit(static_cast<unsigned char>(tag[i]))); ++i)
                letters.push_back(tag[i]);
            return letters.empty() || letters.find(ours) != std::string::npos;
        };
        if (tag.rfind("dmg", 0) == 0) {
            tagged = true;
            here = here || (!color && revisions(3, "C"));
        } else if (tag.rfind("cgb", 0) == 0) {
            tagged = true;
            here = here || (color && revisions(3, "E"));
        } else if (tag.rfind("mgb", 0) == 0 || tag.rfind("sgb", 0) == 0 || tag.rfind("agb", 0) == 0 ||
                   tag.rfind("ags", 0) == 0 || tag.rfind("ncm", 0) == 0) {
            tagged = true;
        } else if (!tag.empty() && tag.find_first_not_of("GSCA") == std::string::npos) {
            // mooneye's groups: G the DMG and MGB, S the SGBs, C the CGB, A the AGB.
            tagged = true;
            here = here || (color ? tag.find('C') != std::string::npos : tag.find('G') != std::string::npos);
        }
    }
    return !tagged || here;
}

// The reference picture for this model next to an LD B,B test, if there is one: age's
// "m3-bg-scx-dmgC.png" for "m3-bg-scx.gb", Mealybug's "m3_bgp_change_dmg_blob.png".
std::string referenceFor(const std::filesystem::path& rom, bool color) {
    const std::string stem = rom.stem().string();
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(rom.parent_path(), ec)) {
        if (e.path().extension() != ".png") continue;
        const std::string name = e.path().stem().string();
        if (name.rfind(stem, 0) != 0 || name.size() <= stem.size()) continue;
        const std::string tags = name.substr(stem.size());
        if (tags[0] == '_') {
            // Mealybug: _dmg_blob, _cgb_c, _cgb_d (no E pictures; D is the nearest).
            if (tags == (color ? "_cgb_d" : "_dmg_blob")) return e.path().generic_string();
        } else if (tags[0] == '-' && tags.find_first_of("-", 1) == std::string::npos &&
                   forThisModel("x" + tags, color) && tags.find("ncm") == std::string::npos) {
            return e.path().generic_string();
        }
    }
    return "";
}


// ---- Gambatte -----------------------------------------------------------------------------

// The digits Gambatte's test ROMs draw: one 8x8 tile for each hexadecimal digit, '#' black
// (gambatte-core's test/testrunner.cpp).
const char* const kGlyphs[16][8] = {
    {"........", ".#######", ".#.....#", ".#.....#", ".#.....#", ".#.....#", ".#.....#", ".#######"},  // 0
    {"........", "....#...", "....#...", "....#...", "....#...", "....#...", "....#...", "....#..."},  // 1
    {"........", ".#######", ".......#", ".......#", ".#######", ".#......", ".#......", ".#######"},  // 2
    {"........", ".#######", ".......#", ".......#", "..######", ".......#", ".......#", ".#######"},  // 3
    {"........", ".#.....#", ".#.....#", ".#.....#", ".#######", ".......#", ".......#", ".......#"},  // 4
    {"........", ".#######", ".#......", ".#......", ".######.", ".......#", ".......#", ".######."},  // 5
    {"........", ".#######", ".#......", ".#......", ".#######", ".#.....#", ".#.....#", ".#######"},  // 6
    {"........", ".#######", ".......#", "......#.", ".....#..", "....#...", "...#....", "...#...."},  // 7
    {"........", "..#####.", ".#.....#", ".#.....#", "..#####.", ".#.....#", ".#.....#", "..#####."},  // 8
    {"........", ".#######", ".#.....#", ".#.....#", ".#######", ".......#", ".......#", ".#######"},  // 9
    {"........", "....#...", "..#...#.", ".#.....#", ".#######", ".#.....#", ".#.....#", ".#.....#"},  // A
    {"........", ".######.", ".#.....#", ".#.....#", ".######.", ".#.....#", ".#.....#", ".######."},  // B
    {"........", "..#####.", ".#.....#", ".#......", ".#......", ".#......", ".#.....#", "..#####."},  // C
    {"........", ".######.", ".#.....#", ".#.....#", ".#.....#", ".#.....#", ".#.....#", ".######."},  // D
    {"........", ".#######", ".#......", ".#......", ".#######", ".#......", ".#......", ".#######"},  // E
    {"........", ".#######", ".#......", ".#......", ".#######", ".#......", ".#......", ".#......"},  // F
};

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// The digits drawn from the corner of the screen are those of `digits` (until its first
// character that is not one). Gambatte compares the top five bits of each channel.
bool picturesDigits(const GameBoy& gb, const std::string& digits, int* wrongDigit = nullptr) {
    const auto& f = gb.frame();
    for (size_t i = 0; i < digits.size() && hexValue(digits[i]) >= 0; ++i)
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x) {
                const bool black = kGlyphs[hexValue(digits[i])][y][x] == '#';
                const uint32_t px = f.pixel(static_cast<int>(i) * 8 + x, y) & 0xF8F8F8;
                if (px != (black ? 0x000000u : 0xF8F8F8u)) {
                    if (wrongDigit) *wrongDigit = static_cast<int>(i);
                    return false;
                }
            }
    return true;
}

// What a Gambatte ROM's name says it should do on this model (empty: nothing for it).
// "dmg08_cgb04c_out3": the digit 3 on both; "dmg08_out3_cgb04c_out5"; "_out5" alone is
// the Color's. "_outaudio1", "_outaudio0": sound or silence. Else a picture beside it,
// "NAME_dmg08.png", "NAME_cgb04c.png" or "NAME_dmg08_cgb04c.png".
std::string gambatteExpectation(const std::string& stem, bool color, std::string* png) {
    png->clear();
    auto after = [&](const char* tag) {
        const size_t at = stem.find(tag);
        return at == std::string::npos ? std::string() : stem.substr(at + std::strlen(tag));
    };
    std::string out = after("dmg08_cgb04c_out");
    if (out.empty()) out = after(color ? "cgb04c_out" : "dmg08_out");
    if (out.empty() && color && stem.find("dmg08_out") == std::string::npos) out = after("_out");
    if (!out.empty()) return out;
    const std::string base = stem.substr(0, stem.size());
    const std::vector<const char*> tags = color ? std::vector<const char*>{"_dmg08_cgb04c", "_cgb04c"}
                                                : std::vector<const char*>{"_dmg08_cgb04c", "_dmg08", "_xdmg08"};
    for (const char* tag : tags) {
        const std::string candidate = base + tag + ".png";
        if (std::filesystem::exists(candidate)) {
            *png = candidate;
            return "png";
        }
    }
    return "";
}

// The picture beside a Gambatte ROM, whose Color shades come from its own formula, not
// plumnin's (which spreads the five bits over eight): the five bits are taken back from
// the frame and put through Gambatte's, and only the top five bits of each channel count.
bool comparePngGambatte(const GameBoy& gb, const std::string& ref, std::string* detail) {
    int w = 0, h = 0, n = 0;
    unsigned char* px = stbi_load(ref.c_str(), &w, &h, &n, 3);
    if (!px) {
        *detail = "no reference " + ref;
        return false;
    }
    const auto& f = gb.frame();
    if (w != f.width || h != f.height) {
        *detail = "reference is " + std::to_string(w) + "x" + std::to_string(h);
        stbi_image_free(px);
        return false;
    }
    const bool color = gb.system() == ConsoleSystem::GameBoyColor;
    int wrong = 0, firstX = -1, firstY = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const unsigned char* p = px + (y * w + x) * 3;
            const uint32_t want = (static_cast<uint32_t>(p[0]) << 16 | static_cast<uint32_t>(p[1]) << 8 | p[2]) & 0xF8F8F8;
            uint32_t got = f.pixel(x, y);
            if (color) {
                const uint32_t r = (got >> 19) & 31, g = (got >> 11) & 31, b = (got >> 3) & 31;
                got = ((r * 13 + g * 2 + b) >> 1) << 16 | ((g * 3 + b) << 1) << 8 | ((r * 3 + g * 2 + b * 11) >> 1);
            }
            if ((got & 0xF8F8F8) != want && !wrong++) firstX = x, firstY = y;
        }
    stbi_image_free(px);
    if (wrong) {
        char b[96];
        std::snprintf(b, sizeof b, "%d pixels differ, first at %d,%d", wrong, firstX, firstY);
        *detail = b;
    }
    return !wrong;
}

Result runGambatte(const std::string& rom, const std::string& expectation, const std::string& png) {
    Result r;
    std::string error;
    auto gb = load(rom, &error);
    if (!gb) {
        r.detail = error;
        return r;
    }
    for (int i = 0; i < 16; ++i) {
        if (i) gb->audio().clearSamples();
        gb->runFrame();
    }
    if (!png.empty()) {
        r.pass = comparePngGambatte(*gb, png, &r.detail);
    } else if (expectation.rfind("audio", 0) == 0) {
        const auto& samples = gb->audio().samples();
        const bool silent = std::all_of(samples.begin(), samples.end(), [&](int16_t v) { return v == samples.front(); });
        const bool wantSound = expectation[5] == '1';
        r.pass = !samples.empty() && silent != wantSound;
        if (!r.pass) r.detail = silent ? "silent, wanted sound" : "sound, wanted silence";
    } else {
        int wrong = 0;
        r.pass = picturesDigits(*gb, expectation, &wrong);
        if (!r.pass) r.detail = "digit " + std::to_string(wrong + 1) + " is not " + expectation.substr(static_cast<size_t>(wrong), 1) + " (wanted " + expectation + ")";
    }
    return r;
}

std::set<std::string> loadKnownFailures(const char* path) {
    std::set<std::string> known;
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);)
        if (!line.empty() && line[0] != '#') known.insert(line);
    return known;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--run") == 0) {
        const std::string rom = argv[2];
        int frames = 600;
        std::string out, ref;
        std::vector<int> peeks;
        for (int i = 3; i + 1 < argc; i += 2) {
            if (!std::strcmp(argv[i], "--frames")) frames = std::atoi(argv[i + 1]);
            else if (!std::strcmp(argv[i], "--png")) out = argv[i + 1];
            else if (!std::strcmp(argv[i], "--ref")) ref = argv[i + 1];
            else if (!std::strcmp(argv[i], "--peek")) peeks.push_back(static_cast<int>(std::strtol(argv[i + 1], nullptr, 16)));
        }
        std::string error;
        auto gb = load(rom, &error);
        if (!gb) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 2;
        }
        int at = -1;
        for (int i = 0; i < frames; ++i) {
            gb->runFrame();
            gb->audio().clearSamples();
            if (gb->hitBreakpoint() && at < 0) at = i;
        }
        const auto regs = gb->registers();
        std::printf("serial: %s\n", gb->serialOutput().c_str());
        std::printf("AF=%04X BC=%04X DE=%04X HL=%04X  LD B,B at frame %d\n", regs[0], regs[1], regs[2], regs[3], at);
        int code = 0;
        std::string text;
        if (blarggRamDone(*gb, &code, &text)) std::printf("A000 result %d: %s\n", code, text.c_str());
        for (int a : peeks) std::printf("%04X: %02X\n", a, gb->peek(static_cast<uint16_t>(a)));
        if (!out.empty()) writePng(*gb, out);
        if (!ref.empty()) {
            std::string detail;
            std::printf("screen: %s %s\n", comparePng(*gb, ref, &detail) ? "same" : "different", detail.c_str());
        }
        return 0;
    }
    if (argc < 2) {
        std::fprintf(stderr, "usage: gb-test-roms ROOT [--all] | --run ROM [--frames N] [--png OUT] [--ref PNG] [--peek ADDR]\n");
        return 2;
    }
    const std::string root = std::string(argv[1]) + "/";
    const bool all = argc > 2 && !std::strcmp(argv[2], "--all");
    int failed = 0, passed = 0;
    const bool onlyGambatte = argc > 2 && !std::strcmp(argv[argc - 1], "--list-failures");
    for (const Test& t : kTests) {
        if (onlyGambatte) break;
        if (!t.expected && !all) continue;
        const Result r = run(root + t.path, t.kind, t.frames, t.reference ? root + t.reference : "");
        std::printf("%s %s%s%s\n", r.pass ? "ok  " : t.expected ? "FAIL" : "fail", t.path, r.detail.empty() ? "" : "  ", r.detail.c_str());
        if (r.pass) ++passed;
        else if (t.expected) ++failed;
    }
    int skipped = 0;
    for (const Folder& folder : kFolders) {
        if (onlyGambatte) break;
        std::vector<std::filesystem::path> roms;
        std::error_code ec;
        for (const auto& e : std::filesystem::recursive_directory_iterator(root + folder.path, ec))
            if (e.path().extension() == ".gb" || e.path().extension() == ".gbc") roms.push_back(e.path());
        std::sort(roms.begin(), roms.end());
        for (const auto& rom : roms) {
            const std::string path = rom.generic_string().substr(root.size());
            std::string error;
            auto probe = load(rom.generic_string(), &error);
            const bool color = probe && probe->system() == ConsoleSystem::GameBoyColor;
            if (!forThisModel(rom.stem().string(), color) || path.find("/sgb/") != std::string::npos) continue;
            Kind kind = folder.kind;
            std::string ref;
            if (kind == Kind::Mooneye || kind == Kind::ScreenAtEnd) {
                ref = referenceFor(rom, color);
                if (!ref.empty()) kind = Kind::ScreenAtEnd;
                else if (kind == Kind::ScreenAtEnd) continue;  // no picture for this model
            }
            const bool expected = !knownFailure(path);
            if (!expected && !all) {
                ++skipped;
                continue;
            }
            const Result r = run(rom.generic_string(), kind, folder.frames, ref);
            std::printf("%s %s%s%s\n", r.pass ? "ok  " : expected ? "FAIL" : "fail", path.c_str(),
                        r.detail.empty() ? "" : "  ", r.detail.c_str());
            if (r.pass) ++passed;
            else if (expected) ++failed;
        }
    }
    if (std::filesystem::is_directory(root + "gambatte")) {
        const auto known = loadKnownFailures(GB_GAMBATTE_KNOWN_FAILURES);
        const bool list = argc > 2 && !std::strcmp(argv[argc - 1], "--list-failures");
        std::vector<std::filesystem::path> roms;
        std::error_code ec;
        for (const auto& e : std::filesystem::recursive_directory_iterator(root + "gambatte", ec))
            if (e.path().extension() == ".gb" || e.path().extension() == ".gbc") roms.push_back(e.path());
        std::sort(roms.begin(), roms.end());
        int gPassed = 0, gFailed = 0, gKnown = 0, gRun = 0;
        for (const auto& rom : roms) {
            const std::string path = rom.generic_string().substr(root.size());
            std::string error;
            auto probe = load(rom.generic_string(), &error);
            if (!probe) continue;
            std::string png;
            const std::string expectation = gambatteExpectation(rom.generic_string().substr(0, rom.generic_string().size() - rom.extension().string().size()),
                                                                probe->system() == ConsoleSystem::GameBoyColor, &png);
            if (expectation.empty()) continue;
            const bool expected = !known.count(path);
            if (!expected && !all && !list) {
                ++gKnown;
                continue;
            }
            const Result r = runGambatte(rom.generic_string(), expectation, png);
            ++gRun;
            if (r.pass) ++gPassed;
            else if (expected) ++gFailed;
            if (list) {
                if (!r.pass) std::printf("%s\n", path.c_str());
            } else if (!r.pass || all) {
                std::printf("%s %s%s%s\n", r.pass ? "ok  " : expected ? "FAIL" : "fail", path.c_str(),
                            r.detail.empty() ? "" : "  ", r.detail.c_str());
            }
        }
        if (!list)
            std::printf("gambatte: %d run, %d passed, %d failed, %d known failures not run (--all runs them)\n", gRun, gPassed,
                        gFailed, gKnown);
        failed += gFailed;
        if (list) return 0;
    }
    if (skipped) std::printf("%d known failures not run (--all runs them)\n", skipped);
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
