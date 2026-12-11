// Runs the NES test ROMs (https://github.com/christopherpow/nes-test-roms) on plumnin's
// NES and says which pass. They are not part of plumnin: clone that repository and give
// its folder.
//
//   nes-test-roms ROOT              the suite below; exit code 1 if one that should pass fails
//   nes-test-roms ROOT --all        also the ones not expected to pass yet
//   nes-test-roms --run ROM [--frames N] [--png OUT] [--pad BUTTONS] [--pal]   one ROM, to look at it
//   nes-test-roms --accuracycoin ROM [--all] [--png OUT]   AccuracyCoin (see below)
//   nes-test-roms --holy-mapperel DIR   Holy Mapperel's ROMs (github.com/pinobatch/holy-mapperel,
//                                       built: its testroms folder): each must find the mapper
//                                       its name says (M4_..., M78.3_...) and a detailed result
//                                       of 0000
//
// A test passes in one of three ways, depending on how it reports:
//   status     blargg's newer ones: 0 at 6000 once DE B0 61 is at 6001 (0x81 asks for a reset)
//   f8         blargg's older ones: 1 in zero page F8 after a number of frames
//   screen     the words it prints on screen once done ("Passed", "PASSED", "$01" for the 2005 ones)

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include "stb_image_write.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include "nes/nes.h"

using plumnin::Nes;

namespace {

enum class Kind { Status, F8, Screen };

struct Test {
    const char* path;
    Kind kind;
    int frames;
    bool expected = true;  // false: known to fail for now
    const char* pad = "";  // buttons held from the start (cpu_timing_test: B for every instruction)
    const char* words = "Passed";  // for Screen: any of these, split by '|'
    int submapper = -1;            // >= 0: the header is rewritten as NES 2.0 with this submapper
    bool pal = false;              // run on a PAL console, whatever the header says

};

const Test kTests[] = {
    // Processor.
    {"instr_test-v5/rom_singles/01-basics.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/02-implied.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/03-immediate.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/04-zero_page.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/05-zp_xy.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/06-absolute.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/07-abs_xy.nes", Kind::Status, 900},
    {"instr_test-v5/rom_singles/08-ind_x.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/09-ind_y.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/10-branches.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/11-stack.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/12-jmp_jsr.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/13-rts.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/14-rti.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/15-brk.nes", Kind::Status, 600},
    {"instr_test-v5/rom_singles/16-special.nes", Kind::Status, 600},
    {"instr_misc/rom_singles/01-abs_x_wrap.nes", Kind::Status, 600},
    {"instr_misc/rom_singles/02-branch_wrap.nes", Kind::Status, 600},
    {"instr_misc/rom_singles/03-dummy_reads.nes", Kind::Status, 600},
    {"instr_misc/rom_singles/04-dummy_reads_apu.nes", Kind::Status, 600},
    {"instr_timing/rom_singles/1-instr_timing.nes", Kind::Status, 1800},
    {"instr_timing/rom_singles/2-branch_timing.nes", Kind::Status, 600},
    {"cpu_timing_test6/cpu_timing_test.nes", Kind::Screen, 1200, true, "B", "PASSED"},
    {"branch_timing_tests/1.Branch_Basics.nes", Kind::F8, 300},
    {"branch_timing_tests/2.Backward_Branch.nes", Kind::F8, 300},
    {"branch_timing_tests/3.Forward_Branch.nes", Kind::F8, 300},
    {"cpu_dummy_reads/cpu_dummy_reads.nes", Kind::Screen, 300},
    {"cpu_dummy_writes/cpu_dummy_writes_oam.nes", Kind::Status, 600},
    {"cpu_dummy_writes/cpu_dummy_writes_ppumem.nes", Kind::Status, 600},
    {"cpu_exec_space/test_cpu_exec_space_ppuio.nes", Kind::Status, 600},
    {"cpu_exec_space/test_cpu_exec_space_apu.nes", Kind::Status, 600},
    {"cpu_interrupts_v2/rom_singles/1-cli_latency.nes", Kind::Status, 600},
    {"cpu_interrupts_v2/rom_singles/2-nmi_and_brk.nes", Kind::Status, 600},
    {"cpu_interrupts_v2/rom_singles/3-nmi_and_irq.nes", Kind::Status, 600},
    {"cpu_interrupts_v2/rom_singles/4-irq_and_dma.nes", Kind::Status, 600},
    {"cpu_interrupts_v2/rom_singles/5-branch_delays_irq.nes", Kind::Status, 600},
    {"cpu_reset/ram_after_reset.nes", Kind::Status, 600},
    {"cpu_reset/registers.nes", Kind::Status, 600},
    // Picture.
    {"blargg_ppu_tests_2005.09.15b/palette_ram.nes", Kind::Screen, 120, true, "", "$01"},
    {"blargg_ppu_tests_2005.09.15b/power_up_palette.nes", Kind::Screen, 120, true, "", "$01"},
    {"blargg_ppu_tests_2005.09.15b/sprite_ram.nes", Kind::Screen, 120, true, "", "$01"},
    {"blargg_ppu_tests_2005.09.15b/vbl_clear_time.nes", Kind::Screen, 120, true, "", "$01"},
    {"blargg_ppu_tests_2005.09.15b/vram_access.nes", Kind::Screen, 120, true, "", "$01"},
    {"ppu_vbl_nmi/rom_singles/01-vbl_basics.nes", Kind::Status, 600},
    {"ppu_vbl_nmi/rom_singles/02-vbl_set_time.nes", Kind::Status, 600},
    {"ppu_vbl_nmi/rom_singles/03-vbl_clear_time.nes", Kind::Status, 600},
    {"ppu_vbl_nmi/rom_singles/04-nmi_control.nes", Kind::Status, 600},
    {"ppu_vbl_nmi/rom_singles/05-nmi_timing.nes", Kind::Status, 600},
    {"ppu_vbl_nmi/rom_singles/06-suppression.nes", Kind::Status, 600},
    {"ppu_vbl_nmi/rom_singles/07-nmi_on_timing.nes", Kind::Status, 600},
    {"ppu_vbl_nmi/rom_singles/08-nmi_off_timing.nes", Kind::Status, 600},
    {"ppu_vbl_nmi/rom_singles/09-even_odd_frames.nes", Kind::Status, 600},
    {"ppu_vbl_nmi/rom_singles/10-even_odd_timing.nes", Kind::Status, 600},
    {"vbl_nmi_timing/1.frame_basics.nes", Kind::F8, 300},
    {"vbl_nmi_timing/2.vbl_timing.nes", Kind::F8, 300},
    {"vbl_nmi_timing/3.even_odd_frames.nes", Kind::F8, 300},
    {"vbl_nmi_timing/4.vbl_clear_timing.nes", Kind::F8, 300},
    {"vbl_nmi_timing/5.nmi_suppression.nes", Kind::F8, 300},
    {"vbl_nmi_timing/6.nmi_disable.nes", Kind::F8, 300},
    {"vbl_nmi_timing/7.nmi_timing.nes", Kind::F8, 300},
    {"sprite_hit_tests_2005.10.05/01.basics.nes", Kind::F8, 120},
    {"sprite_hit_tests_2005.10.05/02.alignment.nes", Kind::F8, 120},
    {"sprite_hit_tests_2005.10.05/03.corners.nes", Kind::F8, 120},
    {"sprite_hit_tests_2005.10.05/04.flip.nes", Kind::F8, 120},
    {"sprite_hit_tests_2005.10.05/05.left_clip.nes", Kind::F8, 120},
    {"sprite_hit_tests_2005.10.05/06.right_edge.nes", Kind::F8, 120},
    {"sprite_hit_tests_2005.10.05/07.screen_bottom.nes", Kind::F8, 120},
    {"sprite_hit_tests_2005.10.05/08.double_height.nes", Kind::F8, 120},
    {"sprite_hit_tests_2005.10.05/09.timing_basics.nes", Kind::F8, 120},
    {"sprite_hit_tests_2005.10.05/10.timing_order.nes", Kind::F8, 120},
    {"sprite_hit_tests_2005.10.05/11.edge_timing.nes", Kind::F8, 120},
    {"sprite_overflow_tests/1.Basics.nes", Kind::F8, 120},
    {"sprite_overflow_tests/2.Details.nes", Kind::F8, 120},
    {"sprite_overflow_tests/3.Timing.nes", Kind::F8, 120},
    {"sprite_overflow_tests/4.Obscure.nes", Kind::F8, 120},
    {"sprite_overflow_tests/5.Emulator.nes", Kind::F8, 120},
    {"oam_read/oam_read.nes", Kind::Status, 600},
    {"oam_stress/oam_stress.nes", Kind::Status, 1800},
    {"ppu_open_bus/ppu_open_bus.nes", Kind::Status, 600},
    {"ppu_read_buffer/test_ppu_read_buffer.nes", Kind::Status, 1800},
    // Sound and DMA.
    {"apu_test/rom_singles/1-len_ctr.nes", Kind::Status, 600},
    {"apu_test/rom_singles/2-len_table.nes", Kind::Status, 600},
    {"apu_test/rom_singles/3-irq_flag.nes", Kind::Status, 600},
    {"apu_test/rom_singles/4-jitter.nes", Kind::Status, 600},
    {"apu_test/rom_singles/5-len_timing.nes", Kind::Status, 600},
    {"apu_test/rom_singles/6-irq_flag_timing.nes", Kind::Status, 600},
    {"apu_test/rom_singles/7-dmc_basics.nes", Kind::Status, 600},
    {"apu_test/rom_singles/8-dmc_rates.nes", Kind::Status, 600},
    {"apu_reset/4015_cleared.nes", Kind::Status, 600},
    {"apu_reset/4017_timing.nes", Kind::Status, 600},
    {"apu_reset/4017_written.nes", Kind::Status, 600},
    {"apu_reset/irq_flag_cleared.nes", Kind::Status, 600},
    {"apu_reset/len_ctrs_enabled.nes", Kind::Status, 600},
    {"apu_reset/works_immediately.nes", Kind::Status, 600},
    {"blargg_apu_2005.07.30/01.len_ctr.nes", Kind::Screen, 300, true, "", "$01"},
    {"blargg_apu_2005.07.30/02.len_table.nes", Kind::Screen, 300, true, "", "$01"},
    {"blargg_apu_2005.07.30/03.irq_flag.nes", Kind::Screen, 300, true, "", "$01"},
    {"blargg_apu_2005.07.30/04.clock_jitter.nes", Kind::Screen, 300, true, "", "$01"},
    {"blargg_apu_2005.07.30/05.len_timing_mode0.nes", Kind::Screen, 300, true, "", "$01"},
    {"blargg_apu_2005.07.30/06.len_timing_mode1.nes", Kind::Screen, 300, true, "", "$01"},
    {"blargg_apu_2005.07.30/07.irq_flag_timing.nes", Kind::Screen, 300, true, "", "$01"},
    {"blargg_apu_2005.07.30/08.irq_timing.nes", Kind::Screen, 300, true, "", "$01"},
    {"blargg_apu_2005.07.30/09.reset_timing.nes", Kind::Screen, 300, true, "", "$01"},
    {"blargg_apu_2005.07.30/10.len_halt_timing.nes", Kind::Screen, 300, true, "", "$01"},
    {"blargg_apu_2005.07.30/11.len_reload_timing.nes", Kind::Screen, 300, true, "", "$01"},
    // These print a CRC of what they saw; which of those listed depends on how the
    // processor and the PPU line up at power on.
    // The same on a PAL console.
    {"pal_apu_tests/01.len_ctr.nes", Kind::F8, 300, true, "", "Passed", -1, true},
    {"pal_apu_tests/02.len_table.nes", Kind::F8, 300, true, "", "Passed", -1, true},
    {"pal_apu_tests/03.irq_flag.nes", Kind::F8, 300, true, "", "Passed", -1, true},
    {"pal_apu_tests/04.clock_jitter.nes", Kind::F8, 300, true, "", "Passed", -1, true},
    {"pal_apu_tests/05.len_timing_mode0.nes", Kind::F8, 300, true, "", "Passed", -1, true},
    {"pal_apu_tests/06.len_timing_mode1.nes", Kind::F8, 300, true, "", "Passed", -1, true},
    {"pal_apu_tests/07.irq_flag_timing.nes", Kind::F8, 300, true, "", "Passed", -1, true},
    {"pal_apu_tests/08.irq_timing.nes", Kind::F8, 300, true, "", "Passed", -1, true},
    {"pal_apu_tests/10.len_halt_timing.nes", Kind::F8, 300, true, "", "Passed", -1, true},
    {"pal_apu_tests/11.len_reload_timing.nes", Kind::F8, 300, true, "", "Passed", -1, true},
    {"dmc_dma_during_read4/dma_2007_read.nes", Kind::Screen, 120, true, "", "159A7A8F|5E3DF9C4"},
    {"dmc_dma_during_read4/dma_2007_write.nes", Kind::Screen, 120},
    {"dmc_dma_during_read4/dma_4016_read.nes", Kind::Screen, 120},
    {"dmc_dma_during_read4/double_2007_read.nes", Kind::Screen, 120, true, "", "85CFD627|F018C287|440EF923|E52F41A5"},
    {"dmc_dma_during_read4/read_write_2007.nes", Kind::Screen, 120},
    {"sprdma_and_dmc_dma/sprdma_and_dmc_dma.nes", Kind::Status, 600},
    {"sprdma_and_dmc_dma/sprdma_and_dmc_dma_512.nes", Kind::Status, 600},
    // Mappers.
    {"mmc3_test_2/rom_singles/1-clocking.nes", Kind::Status, 600},
    {"mmc3_test_2/rom_singles/2-details.nes", Kind::Status, 600},
    {"mmc3_test_2/rom_singles/3-A12_clocking.nes", Kind::Status, 600},
    {"mmc3_test_2/rom_singles/4-scanline_timing.nes", Kind::Status, 600},
    {"mmc3_test_2/rom_singles/5-MMC3.nes", Kind::Status, 600},
    // The older MMC3A and the MMC6 behave otherwise: their headers made NES 2.0 with the
    // submapper (4 and 1) that tells those chips apart.
    {"mmc3_test_2/rom_singles/6-MMC3_alt.nes", Kind::Status, 600, true, "", "Passed", 4},
    {"mmc3_test/1-clocking.nes", Kind::Status, 600},
    {"mmc3_test/2-details.nes", Kind::Status, 600},
    {"mmc3_test/3-A12_clocking.nes", Kind::Status, 600},
    {"mmc3_test/4-scanline_timing.nes", Kind::Status, 600},
    {"mmc3_test/5-MMC3.nes", Kind::Status, 600},
    {"mmc3_test/6-MMC6.nes", Kind::Status, 600, true, "", "Passed", 1},
    {"mmc3_irq_tests/1.Clocking.nes", Kind::F8, 200},
    {"mmc3_irq_tests/2.Details.nes", Kind::F8, 200},
    {"mmc3_irq_tests/3.A12_clocking.nes", Kind::F8, 200},
    {"mmc3_irq_tests/4.Scanline_timing.nes", Kind::F8, 200},
    {"mmc3_irq_tests/5.MMC3_rev_A.nes", Kind::F8, 200, true, "", "Passed", 4},
    {"mmc3_irq_tests/6.MMC3_rev_B.nes", Kind::F8, 200},
};

struct Result {
    bool pass = false;
    std::string detail;
};

// AccuracyCoin (https://github.com/100thCoin/AccuracyCoin, at a4807f1): 147 tests of the
// processor, the DMAs, the sound chip's timing and the PPU on one NROM cartridge. Start on
// its menu runs them all; each leaves its result in a byte of RAM: 1 passed, 2 + 4 * code
// failed (the code says which part, in its README), 0 not run, 3 running.
struct CoinTest {
    uint16_t address;
    const char* page;
    const char* name;
    bool expected = true;  // false: known to fail for now
};
const CoinTest kCoinTests[] = {
    {0x0405, "CPU Behavior", "ROM is not writable"},
    {0x0403, "CPU Behavior", "RAM Mirroring"},
    {0x044D, "CPU Behavior", "PC Wraparound"},
    {0x0474, "CPU Behavior", "The Decimal Flag"},
    {0x0475, "CPU Behavior", "The B Flag"},
    {0x0406, "CPU Behavior", "Dummy read cycles"},
    {0x0407, "CPU Behavior", "Dummy write cycles"},
    {0x0408, "CPU Behavior", "Open Bus"},
    {0x047D, "CPU Behavior", "All NOP instructions"},
    {0x046E, "Addressing mode wraparound", "Absolute Indexed"},
    {0x046F, "Addressing mode wraparound", "Zero Page Indexed"},
    {0x0470, "Addressing mode wraparound", "Indirect"},
    {0x0471, "Addressing mode wraparound", "Indirect, X"},
    {0x0472, "Addressing mode wraparound", "Indirect, Y"},
    {0x0473, "Addressing mode wraparound", "Relative"},
    {0x0409, "Unofficial instructions", "$03 SLO"},
    {0x040A, "Unofficial instructions", "$07 SLO"},
    {0x040B, "Unofficial instructions", "$0F SLO"},
    {0x040C, "Unofficial instructions", "$13 SLO"},
    {0x040D, "Unofficial instructions", "$17 SLO"},
    {0x040E, "Unofficial instructions", "$1B SLO"},
    {0x040F, "Unofficial instructions", "$1F SLO"},
    {0x0419, "Unofficial instructions", "$23 RLA"},
    {0x041A, "Unofficial instructions", "$27 RLA"},
    {0x041B, "Unofficial instructions", "$2F RLA"},
    {0x041C, "Unofficial instructions", "$33 RLA"},
    {0x041D, "Unofficial instructions", "$37 RLA"},
    {0x041E, "Unofficial instructions", "$3B RLA"},
    {0x041F, "Unofficial instructions", "$3F RLA"},
    {0x0420, "Unofficial instructions", "$43 SRE"},
    {0x047F, "Unofficial instructions", "$47 SRE"},
    {0x0422, "Unofficial instructions", "$4F SRE"},
    {0x0423, "Unofficial instructions", "$53 SRE"},
    {0x0424, "Unofficial instructions", "$57 SRE"},
    {0x0425, "Unofficial instructions", "$5B SRE"},
    {0x0426, "Unofficial instructions", "$5F SRE"},
    {0x0427, "Unofficial instructions", "$63 RRA"},
    {0x0428, "Unofficial instructions", "$67 RRA"},
    {0x0429, "Unofficial instructions", "$6F RRA"},
    {0x042A, "Unofficial instructions", "$73 RRA"},
    {0x042B, "Unofficial instructions", "$77 RRA"},
    {0x042C, "Unofficial instructions", "$7B RRA"},
    {0x042D, "Unofficial instructions", "$7F RRA"},
    {0x042E, "Unofficial instructions", "$83 SAX"},
    {0x042F, "Unofficial instructions", "$87 SAX"},
    {0x0430, "Unofficial instructions", "$8F SAX"},
    {0x0431, "Unofficial instructions", "$97 SAX"},
    {0x0432, "Unofficial instructions", "$A3 LAX"},
    {0x0433, "Unofficial instructions", "$A7 LAX"},
    {0x0434, "Unofficial instructions", "$AF LAX"},
    {0x0435, "Unofficial instructions", "$B3 LAX"},
    {0x0436, "Unofficial instructions", "$B7 LAX"},
    {0x0437, "Unofficial instructions", "$BF LAX"},
    {0x0438, "Unofficial instructions", "$C3 DCP"},
    {0x0439, "Unofficial instructions", "$C7 DCP"},
    {0x043A, "Unofficial instructions", "$CF DCP"},
    {0x043B, "Unofficial instructions", "$D3 DCP"},
    {0x043C, "Unofficial instructions", "$D7 DCP"},
    {0x043D, "Unofficial instructions", "$DB DCP"},
    {0x043E, "Unofficial instructions", "$DF DCP"},
    {0x043F, "Unofficial instructions", "$E3 ISC"},
    {0x0440, "Unofficial instructions", "$E7 ISC"},
    {0x0441, "Unofficial instructions", "$EF ISC"},
    {0x0442, "Unofficial instructions", "$F3 ISC"},
    {0x0443, "Unofficial instructions", "$F7 ISC"},
    {0x0444, "Unofficial instructions", "$FB ISC"},
    {0x0445, "Unofficial instructions", "ISCAbsolute"},
    {0x0446, "Unofficial instructions", "$93 SHA"},
    {0x0447, "Unofficial instructions", "$9F SHA"},
    {0x0448, "Unofficial instructions", "$9B SHS"},
    {0x0449, "Unofficial instructions", "$9C SHY"},
    {0x044A, "Unofficial instructions", "$9E SHX"},
    {0x044B, "Unofficial instructions", "$BB LAE"},
    {0x0410, "Unofficial Immediates", "$0B ANC"},
    {0x0411, "Unofficial Immediates", "$2B ANC"},
    {0x0412, "Unofficial Immediates", "$4B ASR"},
    {0x0413, "Unofficial Immediates", "$6B ARR"},
    {0x0414, "Unofficial Immediates", "$8B ANE"},
    {0x0415, "Unofficial Immediates", "$AB LXA"},
    {0x0416, "Unofficial Immediates", "$CB AXS"},
    {0x0417, "Unofficial Immediates", "$EB SBC"},
    {0x0461, "CPU Interrupts", "Interrupt flag latency"},
    {0x0462, "CPU Interrupts", "NMI Overlap BRK"},
    {0x0463, "CPU Interrupts", "NMI Overlap IRQ"},
    {0x046C, "APU Registers and DMA tests", "DMA + Open Bus"},
    {0x0488, "APU Registers and DMA tests", "DMA + $2002 Read"},
    {0x044C, "APU Registers and DMA tests", "DMA + $2007 Read"},
    {0x044F, "APU Registers and DMA tests", "DMA + $2007 Write"},
    {0x045D, "APU Registers and DMA tests", "DMA + $4015 Read"},
    {0x045E, "APU Registers and DMA tests", "DMA + $4016 Read"},
    {0x046B, "APU Registers and DMA tests", "DMC DMA Bus Conflicts"},
    {0x0477, "APU Registers and DMA tests", "DMC DMA + OAM DMA"},
    {0x0479, "APU Registers and DMA tests", "Explicit DMA Abort"},
    {0x0478, "APU Registers and DMA tests", "Implicit DMA Abort", false},
    {0x0465, "APU Tests", "Length Counter"},
    {0x0466, "APU Tests", "Length Table"},
    {0x0467, "APU Tests", "Frame Counter IRQ"},
    {0x0468, "APU Tests", "Frame Counter 4-step"},
    {0x0469, "APU Tests", "Frame Counter 5-step"},
    {0x046A, "APU Tests", "Delta Modulation Channel"},
    {0x045C, "APU Tests", "APU Register Activation"},
    {0x045F, "APU Tests", "Controller Strobing"},
    {0x047A, "APU Tests", "Controller Clocking"},
    {0x0460, "CPU Behavior 2", "Instruction Timing"},
    {0x046D, "CPU Behavior 2", "Implied Dummy Reads"},
    {0x048B, "CPU Behavior 2", "Branch Dummy Reads"},
    {0x047C, "CPU Behavior 2", "JSR Edge Cases"},
    {0x0490, "CPU Behavior 2", "Internal Data Bus"},
    {0x0496, "CPU Behavior 2", "DMA Landing on Write"},
    {0x0497, "CPU Behavior 2", "DMC Reload Timing"},
    {0x0498, "CPU Behavior 2", "DMC Playback Rate"},
    {0x0485, "PPU Behavior", "CHR ROM is not writable"},
    {0x0404, "PPU Behavior", "PPU Register Mirroring"},
    {0x044E, "PPU Behavior", "PPU Register Open Bus"},
    {0x0476, "PPU Behavior", "PPU Read Buffer"},
    {0x047E, "PPU Behavior", "Palette RAM Quirks"},
    {0x0450, "PPU VBlank Timing", "VBlank beginning"},
    {0x0451, "PPU VBlank Timing", "VBlank end"},
    {0x0452, "PPU VBlank Timing", "NMI Control"},
    {0x0453, "PPU VBlank Timing", "NMI Timing"},
    {0x0454, "PPU VBlank Timing", "NMI Suppression"},
    {0x0455, "PPU VBlank Timing", "NMI at VBlank end"},
    {0x0456, "PPU VBlank Timing", "NMI disabled at VBlank"},
    {0x0459, "Sprite Evaluation", "Sprite overflow behavior"},
    {0x0457, "Sprite Evaluation", "Sprite 0 Hit behavior"},
    {0x048D, "Sprite Evaluation", "$2002 flag timing"},
    {0x0489, "Sprite Evaluation", "Suddenly Resize Sprite"},
    {0x0494, "Sprite Evaluation", "Misaligned OAM DMA"},
    {0x0458, "Sprite Evaluation", "Arbitrary Sprite zero"},
    {0x045A, "Sprite Evaluation", "Misaligned OAM behavior"},
    {0x047B, "Sprite Evaluation", "OAM Corruption", false},
    {0x0482, "PPU Misc.", "t Register Quirks"},
    {0x045B, "PPU Misc.", "Address $2004 behavior"},
    {0x0480, "PPU Misc.", "INC $4014"},
    {0x0486, "PPU Misc.", "Rendering Flag Behavior"},
    {0x048A, "PPU Misc.", "$2007 read w/ rendering"},
    {0x048C, "PPU Misc.", "$2004 Stress Test"},
    {0x048E, "PPU Misc.", "$2007 Stress Test", false},
    {0x0481, "Advanced Background Evaluation", "Attributes As Tiles"},
    {0x0483, "Advanced Background Evaluation", "Stale BG Shift Registers"},
    {0x0487, "Advanced Background Evaluation", "BG Serial In"},
    {0x0491, "Advanced Background Evaluation", "ALE + Read", false},
    {0x0492, "Advanced Background Evaluation", "Hybrid Addresses"},
    {0x0484, "Advanced Sprite Evaluation", "Sprites On Scanline 0"},
    {0x048F, "Advanced Sprite Evaluation", "Stale Sprite Shift Regs"},
    {0x0493, "Advanced Sprite Evaluation", "Frozen OAM2 Increment"},
    {0x0495, "Advanced Sprite Evaluation", "Misaligned OAM2 Address"},
};

plumnin::PadState padFrom(const std::string& buttons) {
    plumnin::PadState p;
    for (char c : buttons) {
        if (c == 'A') p.a = true;
        if (c == 'B') p.b = true;
        if (c == 'S') p.start = true;
        if (c == 's') p.select = true;
    }
    return p;
}

std::unique_ptr<Nes> load(const std::string& path, std::string* error, int submapper = -1) {
    auto nes = std::make_unique<Nes>();
    if (submapper < 0) {
        if (!nes->loadRom(path, error)) return nullptr;
    } else {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) {
            *error = "cannot open";
            return nullptr;
        }
        std::vector<uint8_t> rom;
        uint8_t buf[4096];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) rom.insert(rom.end(), buf, buf + n);
        std::fclose(f);
        if (rom.size() < 16) return nullptr;
        rom[7] = static_cast<uint8_t>((rom[7] & 0xF3) | 0x08);
        rom[8] = static_cast<uint8_t>(submapper << 4);
        if (!nes->loadRomData(std::move(rom), error)) return nullptr;
    }
    nes->setSampleRate(44100);
    return nes;
}

bool hasSignature(const Nes& nes) {
    return nes.peek(0x6001) == 0xDE && nes.peek(0x6002) == 0xB0 && nes.peek(0x6003) == 0x61;
}

std::string statusText(const Nes& nes) {
    std::string s;
    for (uint16_t a = 0x6004; a < 0x7000; ++a) {
        const uint8_t c = nes.peek(a);
        if (!c) break;
        s += static_cast<char>(c);
    }
    return s;
}

std::string oneLine(std::string s) {
    for (char& c : s)
        if (c == '\n') c = ' ';
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s.size() > 160 ? s.substr(0, 160) + "..." : s;
}

// Runs a test as its kind says, up to its frames (status tests may end sooner).
Result runTest(Nes& nes, const Test& t) {
    nes.setPads(padFrom(t.pad), {});
    int resetAt = -1;
    bool afterReset = false;  // the 0x81 still there is the old request until the test clears it
    for (int f = 0; f < t.frames; ++f) {
        nes.runFrame();
        if (t.kind != Kind::Status || !hasSignature(nes)) continue;
        const uint8_t status = nes.peek(0x6000);
        if (afterReset) {
            if (status != 0x81) afterReset = false;
            continue;
        }
        if (status == 0x81) {
            // Asks for the reset button, at least 100 ms later.
            if (resetAt < 0) resetAt = f + 10;
            if (f == resetAt) {
                nes.reset();
                resetAt = -1;
                afterReset = true;
            }
            continue;
        }
        if (status < 0x80) {
            // A few more frames so the text is complete.
            for (int i = 0; i < 5; ++i) nes.runFrame();
            break;
        }
    }
    Result r;
    switch (t.kind) {
        case Kind::Status:
            if (!hasSignature(nes)) {
                r.detail = "no result at 6000; screen: " + oneLine(nes.screenText());
                break;
            }
            r.pass = nes.peek(0x6000) == 0;
            r.detail = "status " + std::to_string(nes.peek(0x6000)) + ": " + oneLine(statusText(nes));
            break;
        case Kind::F8:
            r.pass = nes.peek(0xF8) == 1;
            r.detail = "result " + std::to_string(nes.peek(0xF8)) + "; screen: " + oneLine(nes.screenText());
            break;
        case Kind::Screen: {
            const std::string text = nes.screenText(), words = t.words;
            size_t start = 0;
            while (!r.pass && start <= words.size()) {
                size_t end = words.find('|', start);
                if (end == std::string::npos) end = words.size();
                r.pass = text.find(words.substr(start, end - start)) != std::string::npos;
                start = end + 1;
            }
            r.detail = oneLine(text);
            break;
        }
    }
    return r;
}

bool writePng(const Nes& nes, const std::string& path) {
    const auto& f = nes.frame();
    std::vector<unsigned char> rgb(static_cast<size_t>(f.width * f.height * 3));
    for (int y = 0; y < f.height; ++y)
        for (int x = 0; x < f.width; ++x) {
            const uint32_t c = f.pixel(x, y);
            unsigned char* p = &rgb[static_cast<size_t>((y * f.width + x) * 3)];
            p[0] = static_cast<unsigned char>(c >> 16), p[1] = static_cast<unsigned char>(c >> 8),
            p[2] = static_cast<unsigned char>(c);
        }
    return stbi_write_png(path.c_str(), f.width, f.height, 3, rgb.data(), f.width * 3) != 0;
}

int runAccuracyCoin(int argc, char** argv) {
    std::string rom, png;
    bool all = false;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--png" && i + 1 < argc) png = argv[++i];
        else if (a == "--all") all = true;
        else rom = a;
    }
    std::string error;
    auto nes = load(rom, &error);
    if (!nes) {
        std::fprintf(stderr, "%s: %s\n", rom.c_str(), error.c_str());
        return 2;
    }
    // The menu, then Start held for a few frames: every test, one after the other.
    for (int f = 0; f < 30; ++f) nes->runFrame();
    plumnin::PadState start;
    start.start = true;
    nes->setPads(start, {});
    for (int f = 0; f < 10; ++f) nes->runFrame();
    nes->setPads({}, {});
    // Done when every result is in (none 0 or 3); two minutes at most.
    auto done = [&] {
        for (const CoinTest& t : kCoinTests) {
            const uint8_t v = nes->peek(t.address);
            if (v == 0 || v == 3) return false;
        }
        return true;
    };
    int frames = 0;
    for (; frames < 60 * 120 && !done(); ++frames) nes->runFrame();
    for (int f = 0; f < 30; ++f) nes->runFrame();  // the table of results drawn
    int passed = 0, failed = 0, unexpected = 0, skipped = 0;
    for (const CoinTest& t : kCoinTests) {
        const uint8_t v = nes->peek(t.address);
        const bool pass = (v & 3) == 1;
        char detail[48] = "";
        if (!pass) {
            if ((v & 3) == 2) std::snprintf(detail, sizeof detail, "  error %X", v >> 2);
            else std::snprintf(detail, sizeof detail, "  not run (%02X)", v);
        }
        if (!t.expected && !all && !pass) {
            ++skipped;
            continue;
        }
        std::printf("%s %s: %s%s\n", pass ? "pass" : t.expected ? "FAIL" : "fail", t.page, t.name, detail);
        if (pass) ++passed;
        else if (++failed && t.expected) ++unexpected;
    }
    std::printf("\nAccuracyCoin, %d frames: %d passed, %d failed (%d expected to pass), %d known failures\n", frames,
                passed, failed, unexpected, skipped);
    if (!png.empty() && !writePng(*nes, png)) std::fprintf(stderr, "could not write %s\n", png.c_str());
    return unexpected ? 1 : 0;
}

int runOne(int argc, char** argv) {
    std::string rom, png, pad;
    int frames = 600;
    bool pal = false;
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--frames" && i + 1 < argc) frames = std::atoi(argv[++i]);
        else if (a == "--png" && i + 1 < argc) png = argv[++i];
        else if (a == "--pad" && i + 1 < argc) pad = argv[++i];
        else if (a == "--pal") pal = true;
        else rom = a;
    }
    std::string error;
    auto nes = load(rom, &error);
    if (!nes) {
        std::fprintf(stderr, "%s: %s\n", rom.c_str(), error.c_str());
        return 2;
    }
    if (pal) nes->setRegion(plumnin::Region::EuropePal);
    Test t{rom.c_str(), Kind::Status, frames};
    t.pad = pad.c_str();
    const Result r = runTest(*nes, t);
    std::printf("6000: %s\nF8: %d\nscreen:\n%s\n", r.detail.c_str(), nes->peek(0xF8), nes->screenText().c_str());
    if (!png.empty() && !writePng(*nes, png)) std::fprintf(stderr, "could not write %s\n", png.c_str());
    return 0;
}

// Holy Mapperel finds the mapper, the PRG and CHR sizes, then prints a four-digit detailed
// result (PRG RAM, PRG ROM, IRQ, CHR), 0000 when all is as it should be.
int runHolyMapperel(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> roms;
    for (const auto& e : std::filesystem::directory_iterator(dir))
        if (e.path().extension() == ".nes") roms.push_back(e.path());
    std::sort(roms.begin(), roms.end());
    int bad = 0;
    for (const auto& rom : roms) {
        const std::string name = rom.filename().string();
        std::string error;
        auto nes = load(rom.string(), &error);
        std::string text;
        if (nes) {
            for (int f = 0; f < 900; ++f) nes->runFrame();
            text = nes->screenText();
        } else {
            text = error;
        }
        // The first line starts with the mapper's number, three digits.
        const int mapper = std::atoi(name.c_str() + 1);
        char want[8];
        std::snprintf(want, sizeof want, "%03d", mapper);
        size_t first = text.find_first_not_of(" \n");
        const bool found = first != std::string::npos && text.compare(first, 3, want) == 0;
        const bool pass = found && text.find(": 0000") != std::string::npos;
        if (!pass) ++bad;
        std::printf("%s %s%s\n", pass ? "pass" : "FAIL", name.c_str(), pass ? "" : (": " + oneLine(text)).c_str());
    }
    std::printf("Holy Mapperel: %zu ROMs, %d failed\n", roms.size(), bad);
    return bad || roms.empty() ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--run") == 0) return runOne(argc, argv);
    if (argc == 3 && std::strcmp(argv[1], "--holy-mapperel") == 0) return runHolyMapperel(argv[2]);
    if (argc >= 3 && std::strcmp(argv[1], "--accuracycoin") == 0) return runAccuracyCoin(argc, argv);
    if (argc < 2) {
        std::fprintf(stderr, "usage: nes-test-roms ROOT [--all] | --run ROM [--frames N] [--png OUT] [--pad AB] |\n"
                             "       --accuracycoin ROM [--all] [--png OUT]\n");
        return 2;
    }
    const std::filesystem::path root = argv[1];
    const bool all = argc >= 3 && std::strcmp(argv[2], "--all") == 0;
    int passed = 0, failed = 0, unexpected = 0, skipped = 0;
    for (const Test& t : kTests) {
        if (!t.expected && !all) {
            ++skipped;
            continue;
        }
        const std::string path = (root / t.path).string();
        std::string error;
        auto nes = load(path, &error, t.submapper);
        Result r;
        if (!nes) r.detail = error;
        else {
            if (t.pal) nes->setRegion(plumnin::Region::EuropePal);
            r = runTest(*nes, t);
        }
        std::printf("%s %s%s%s\n", r.pass ? "pass" : "FAIL", t.path, r.pass ? "" : "  ", r.pass ? "" : r.detail.c_str());
        if (r.pass) {
            ++passed;
        } else {
            ++failed;
            if (t.expected) ++unexpected;
        }
    }
    std::printf("\n%d passed, %d failed (%d expected to pass), %d known failures not run\n", passed, failed, unexpected,
                skipped);
    return unexpected ? 1 : 0;
}
