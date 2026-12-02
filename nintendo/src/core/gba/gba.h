#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "../console.h"
#include "../gb/gb_apu.h"
#include "gba_cart.h"
#include "gba_cpu.h"
#include "gba_ppu.h"

namespace plumnin {

// The Game Boy Advance: the ARM7TDMI at 16.78 MHz, its picture, the Game Boy's four
// sound channels with two of samples, DMA, timers and the cartridge's saves and clock.
// With the BIOS the player puts in a firmware folder (gba_bios.bin) it starts as the
// console does, with its logo; without it, at the cartridge, and the BIOS's calls (SWI)
// are answered here.
class GameBoyAdvance : public Console, private gba::Bus {
public:
    GameBoyAdvance();
    ~GameBoyAdvance() override;

    ConsoleSystem system() const override { return ConsoleSystem::GameBoyAdvance; }
    std::string title() const override { return cart_.title(); }
    void reset() override;
    void powerCycle() override;
    int ports() const override { return 1; }
    void runFrame() override;
    const VideoFrame& frame() const override { return *frame_; }
    double refreshRate() const override { return 16777216.0 / gba::kCyclesPerFrame; }
    void setSampleRate(double hz) override {
        outputRate_ = hz;
        apu_.setSampleRate(hz);
    }

    bool hasSaveData() const override { return cart_.saveType() != gba::SaveType::None; }
    std::vector<uint8_t> saveData() const override { return cart_.saveData(); }
    void loadSaveData(const std::vector<uint8_t>& data) override { cart_.loadSaveData(data); }
    bool saveDataChanged() const override { return cart_.saveChanged(); }
    void clearSaveDataChanged() override { cart_.clearSaveChanged(); }

    CheatDecoder cheatDecoder() const override { return decoder(); }
    void setCheats(const std::vector<CheatPatch>& patches) override;
    static CheatDecoder decoder();
    static const char* cheatFormats();

    std::vector<MemoryRegion> memoryMap() override;
    uint32_t achievementsConsole() const override { return 5; }

    // The BIOS file the player chose (the program's BIOS window), looked at before the
    // firmware folders. For every one made from then on.
    static void setBiosFile(std::string path);
    // Whether it runs the player's BIOS (else the calls to it are answered here).
    bool realBios() const { return hasBios_; }
    gba::SaveType saveType() const { return cart_.saveType(); }
    bool hasClock() const { return cart_.hasRtc(); }
    // For tests: the processor, and the memory as the processor sees it.
    const gba::Arm7& cpu() const { return cpu_; }
    uint32_t peek32(uint32_t address);
    // The cartridge's ROM, as loaded.
    const std::vector<uint8_t>& rom() const { return cart_.rom(); }
    // Runs from `entry` without a BIOS even if there is one (the test ROMs).
    void setForceHle(bool on) { forceHle_ = on; }

protected:
    void saveBlocks(StateBlocks& blocks) override;
    bool loadBlock(uint32_t id, StateReader& r) override;
    bool insert(const std::vector<uint8_t>& rom, std::string* error) override;

private:
    // gba::Bus.
    uint32_t read32(uint32_t address, bool seq) override;
    uint16_t read16(uint32_t address, bool seq) override;
    uint8_t read8(uint32_t address, bool seq) override;
    void write32(uint32_t address, uint32_t value, bool seq) override;
    void write16(uint32_t address, uint16_t value, bool seq) override;
    void write8(uint32_t address, uint8_t value, bool seq) override;
    uint32_t fetch32(uint32_t address, bool seq) override;
    uint16_t fetch16(uint32_t address, bool seq) override;
    void idle(int cycles) override { now_ += static_cast<uint64_t>(cycles); }
    bool softwareInterrupt(uint8_t number) override;

    // The memory without the cycles.
    uint16_t load16(uint32_t address);
    uint8_t load8(uint32_t address);
    void store16(uint32_t address, uint16_t value, uint16_t mask);
    void store8(uint32_t address, uint8_t value);
    uint32_t biosRead32(uint32_t address);
    // What an access to `address` costs (16 or 32 bits wide).
    int waits(uint32_t address, bool seq, bool wide) const {
        const uint32_t r = (address >> 24) & 15;
        return wide ? (seq ? waitS32_[r] : waitN32_[r]) : (seq ? waitS16_[r] : waitN16_[r]);
    }
    void updateWaits();

    uint16_t ioRead16(uint32_t offset);
    void ioWrite16(uint32_t offset, uint16_t value, uint16_t mask);

    // Time.
    void runUntil(uint64_t target);
    void catchUp(uint64_t cycles);
    void tickTimers(uint64_t cycles);
    void timerOverflow(int n);
    void syncSound();
    void raise(int bit) { if_ = static_cast<uint16_t>(if_ | 1u << bit); }
    bool irqPending() const { return ime_ && (ie_ & if_); }
    void checkKeypad();

    // DMA.
    void dmaControl(int n, uint16_t old, uint16_t value);
    void dmaTrigger(int timing);
    void runDma(int n);
    void soundFifoRequest(int fifo);

    // The BIOS's calls, answered here (gba_bios.cpp).
    void hleBios(uint8_t number);
    void hleIntrWait(bool discard, uint32_t flags);
    void hleCpuSet(bool fast);
    void hleBitUnpack();
    void hleLz77(bool vram);
    void hleHuffman();
    void hleRunLength(bool vram);
    void hleDiff(bool sixteen, bool vram);
    void hleBgAffine();
    void hleObjAffine();
    void hleRegisterRamReset(uint32_t flags);
    void hleSoftReset();
    void writeOut(uint32_t address, const std::vector<uint8_t>& data, bool halfwords);
    void buildStubBios();

    void applyRamCheats();

    std::unique_ptr<VideoFrame> frame_;
    gba::Arm7 cpu_;
    gba::Ppu ppu_;
    gb::Apu apu_;
    gba::Cartridge cart_;

    std::vector<uint8_t> bios_;
    bool hasBios_ = false, forceHle_ = false;
    uint32_t biosLatch_ = 0;
    std::array<uint8_t, 0x40000> ewram_{};
    std::array<uint8_t, 0x8000> iwram_{};

    // Registers.
    uint16_t ie_ = 0, if_ = 0, waitcnt_ = 0;
    bool ime_ = false;
    uint16_t dispstat_ = 0, vcount_ = 0;
    uint16_t keycnt_ = 0, keys_ = 0x3FF;
    uint16_t soundcntH_ = 0, soundcntX_ = 0, soundbias_ = 0x200;
    uint8_t postflg_ = 0;
    bool halted_ = false;
    // IntrWait halted and runs again once an interrupt is served: then it must not throw
    // away the flags again, or VBlankIntrWait would wait for ever.
    bool intrWaiting_ = false;
    std::array<uint8_t, 0x20> sio_{};
    uint16_t rcnt_ = 0x8000;

    struct Dma {
        uint32_t sad = 0, dad = 0;
        uint16_t cnt = 0, control = 0;
        uint32_t src = 0, dst = 0, count = 0;
    };
    std::array<Dma, 4> dma_{};
    int dmaActive_ = -1;

    struct Timer {
        uint16_t reload = 0, control = 0, counter = 0;
        uint32_t sub = 0;  // cycles towards the next tick
    };
    std::array<Timer, 4> timers_{};

    struct Fifo {
        std::array<int8_t, 32> data{};
        uint8_t read = 0, count = 0;
        int8_t sample = 0;
    };
    std::array<Fifo, 2> fifo_{};

    // Cycles since power on, and how far the sound, the timers and the frame sequencer
    // have been brought.
    uint64_t now_ = 0, soundAt_ = 0, timersAt_ = 0, sequencerAt_ = 0;
    uint64_t lineStart_ = 0;
    int waitN16_[16] = {}, waitS16_[16] = {}, waitN32_[16] = {}, waitS32_[16] = {};
    bool prefetch_ = false;

    std::vector<CheatPatch> ramCheats_;
};

}  // namespace plumnin
