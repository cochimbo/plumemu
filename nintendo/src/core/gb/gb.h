#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "../console.h"
#include "../cpu_tracer.h"
#include "gb_apu.h"
#include "gb_cart.h"
#include "gb_look.h"
#include "gb_ppu.h"
#include "gb_sgb.h"

namespace plumnin {

// The Game Boy and the Game Boy Color. Which one is decided by the cartridge: a game
// made for the Color (bit 7 of byte 0x143) runs on a Color, the rest on a Game Boy,
// with its four shades. It starts where the boot ROM leaves the console.
class GameBoy : public Console {
public:
    GameBoy();
    ~GameBoy() override;

    ConsoleSystem system() const override { return color_ ? ConsoleSystem::GameBoyColor : ConsoleSystem::GameBoy; }
    std::string title() const override { return cart_.title(); }
    void reset() override;
    void powerCycle() override;
    int ports() const override { return 1; }
    void runFrame() override;
    const VideoFrame& frame() const override { return *frame_; }
    double refreshRate() const override { return 4194304.0 / gb::kDotsPerFrame; }
    void setSampleRate(double hz) override {
        outputRate_ = hz;
        apu_.setSampleRate(hz);
    }
    bool synthSupported() const override { return true; }

    bool hasSaveData() const override { return cart_.hasBattery(); }
    std::vector<uint8_t> saveData() const override { return cart_.saveData(); }
    void loadSaveData(const std::vector<uint8_t>& data) override { cart_.loadSaveData(data); }
    bool saveDataChanged() const override { return cart_.ramChanged(); }
    void clearSaveDataChanged() override { cart_.clearRamChanged(); }

    CheatDecoder cheatDecoder() const override;
    void setCheats(const std::vector<CheatPatch>& patches) override;

    std::vector<MemoryRegion> memoryMap() override;
    uint32_t achievementsConsole() const override { return color_ ? 6 : 4; }

    // The shades of a Game Boy game, lightest first (the green of its screen by default).
    void setDmgPalette(const std::array<uint32_t, 4>& colours) { ppu_.setDmgPalette(colours); }

    // The model the next game runs on (gb::Model): a cartridge made for the Color cannot run on
    // the others, and takes the Color. Chosen when the game is loaded; it stays until changed.
    static void setNextModel(gb::Model model) { nextModel_ = model; }
    // Changes the model of the game being played (a reset has to follow); the same one again does nothing.
    void setModel(gb::Model model);
    // The model the game runs on now.
    gb::Model model() const { return model_; }
    // What the four shades of an original Game Boy game look like: a gb::Palette (Auto: the model's
    // own), and the player's own four colours for PaletteCustom. Takes effect at once.
    void setPalette(int palette, const gb::Shades& custom);
    // The Super Game Boy's border and colours, for the tests.
    const gb::Sgb& sgb() const { return sgb_; }
    bool onSuperGameBoy() const { return model_ == gb::Model::Sgb || model_ == gb::Model::Sgb2; }
    // What the game sent through the link cable (blargg's tests print their results there).
    const std::string& serialOutput() const { return serial_; }
    // The registers, for tests: A F B C D E H L, then SP and PC.
    std::array<uint16_t, 4> registers() const {
        return {static_cast<uint16_t>(a_ << 8 | f_), static_cast<uint16_t>(b_ << 8 | c_),
                static_cast<uint16_t>(d_ << 8 | e_), static_cast<uint16_t>(h_ << 8 | l_)};
    }
    // The last instruction run was LD B,B, which test ROMs use to say they are done.
    bool hitBreakpoint() const { return breakpoint_; }
    uint8_t peek(uint16_t address) const;

    // Sacar canciones (songs.cpp) watches the processor through a tracer, and runs pieces
    // of the game's code on their own with what follows.
    using Tracer = CpuTracer;
    void setTracer(Tracer* tracer) { tracer_ = tracer; }
    struct Cpu {
        uint8_t a = 0, f = 0, b = 0, c = 0, d = 0, e = 0, h = 0, l = 0;
        uint16_t sp = 0, pc = 0;
        bool ime = false;
    };
    Cpu cpu() const { return {a_, f_, b_, c_, d_, e_, h_, l_, sp_, pc_, ime_}; }
    // Also wakes it from HALT or STOP.
    void setCpu(const Cpu& c) {
        a_ = c.a, f_ = c.f, b_ = c.b, c_ = c.c, d_ = c.d, e_ = c.e, h_ = c.h, l_ = c.l, sp_ = c.sp, pc_ = c.pc;
        ime_ = c.ime;
        halted_ = stopped_ = eiDelay_ = haltBug_ = false;
    }
    // The banks mapped now: the cartridge's, and the Color's work RAM's.
    struct Banks {
        gb::Cartridge::Banks cart;
        uint8_t wram = 1;
    };
    Banks banks() const { return {cart_.banks(), wramBank_}; }
    void setBanks(const Banks& b) {
        cart_.setBanks(b.cart);
        wramBank_ = b.wram;
    }
    // The picture processor, for the level readers (level_reader_gb.cpp).
    const gb::Ppu& ppu() const { return ppu_; }
    size_t romBank() const { return cart_.romBankNumber(); }
    size_t romSize() const { return cart_.romSize(); }
    // A byte of the ROM by its offset in it, whatever is mapped.
    uint8_t romAt(size_t offset) const { return cart_.romAt(offset); }
    // One instruction, or an interrupt served.
    void stepInstruction() { step(); }
    // For the processor's tests (gb-single-step): every read and write goes to these 64 KB
    // instead of the console's bus. nullptr puts the bus back.
    void setFlatMemory(uint8_t* memory) { flat_ = memory; }
    // M-cycles since power on.
    uint64_t cycleCount() const { return cycles_; }
    // `dots` of the sound chip's clock with nothing else running: only the sound chip
    // (or not even it, for listening to what is written to it).
    void idleSound(uint64_t dots, bool chip) {
        if (!chip) {
            soundClock_ += dots;
            return;
        }
        for (uint64_t i = 0; i < dots; i += 4) {
            apu_.run(4);
            soundClock_ += 4;
            if (soundClock_ % 8192 < 4) apu_.frameSequencerClock();
            else if (soundClock_ % 8192 - 4096 < 4) apu_.frameSequencerSecondary();
        }
    }
    void poke(uint16_t address, uint8_t value) { busWrite(address, value); }
    uint8_t interruptEnable() const { return ie_; }
    void setInterruptEnable(uint8_t v) { ie_ = v; }
    void clearInterrupts() { if_ &= 0xE0; }
    uint64_t soundClock() const { return soundClock_; }
    bool doubleSpeed() const { return doubleSpeed_; }

    static CheatDecoder decoder();
    static const char* cheatFormats();

protected:
    void saveBlocks(StateBlocks& blocks) override;
    bool loadBlock(uint32_t id, StateReader& r) override;
    bool insert(const std::vector<uint8_t>& rom, std::string* error) override;

private:
    // One M-cycle of everything but the processor: timer, picture, sound, DMA, link.
    void tick();
    // The HBlank DMA starts at the first memory access after the blank begins, even
    // within an instruction, but waits for an interrupt dispatch to finish.
    void hdmaPoll();
    bool dispatching_ = false;
    void speedSwitchPause();
    uint8_t read(uint16_t address) {
        if (!dispatching_) hdmaPoll();
        tick();
        const uint8_t v = dmaCopying_ && address < 0xFE00 && dmaConflicts(address) ? conflictRead(address)
                                                                                     : busRead(address);
        if (tracer_) tracer_->access(address, v, false);
        return v;
    }
    void write(uint16_t address, uint8_t value) {
        if (!dispatching_) hdmaPoll();
        tick();
        if (tracer_) tracer_->access(address, value, true);
        if (dmaCopying_ && address < 0xFE00 && dmaConflicts(address)) conflictWrite(address, value);
        else busWrite(address, value);
    }
    enum class Bus { Main, Ram, Video };
    Bus busOf(uint16_t address) const;
    uint16_t dmaBus() const;
    bool dmaConflicts(uint16_t address) const;
    uint8_t conflictRead(uint16_t address);
    void conflictWrite(uint16_t address, uint8_t value);
    uint8_t busRead(uint16_t address) const;
    uint8_t dmaRead(uint16_t address) const;
    void busWrite(uint16_t address, uint8_t value);
    uint8_t readIo(uint16_t address) const;
    void writeIo(uint16_t address, uint8_t value);
    void setDiv(uint16_t value);
    void timaIncrement();
    bool timerBit(uint16_t div) const;
    void hdmaBlock();
    uint8_t joypad() const;
    void updateJoypad();
    void applyRamCheats();

    // The model the cartridge runs on, from the one asked for; the picture's size and colours.
    void chooseModel();
    void setupFrame();
    void applyLook();

    // The processor (gb_cpu.cpp).
    void step();
    void execute(uint8_t op);
    void executeCb();
    void interrupt();
    uint8_t fetch() {
        const uint8_t v = read(pc_);
        if (haltBug_) haltBug_ = false;
        else ++pc_;
        return v;
    }
    uint16_t fetch16() {
        const uint8_t lo = fetch();
        return static_cast<uint16_t>(lo | fetch() << 8);
    }
    void push(uint16_t v);
    uint16_t pop();
    uint8_t& reg(int r);
    uint8_t getR(int r);
    void setR(int r, uint8_t v);
    void alu(int op, uint8_t v);
    uint8_t inc(uint8_t v);
    uint8_t dec(uint8_t v);
    uint8_t cb(int op, uint8_t v);
    bool condition(int cc) const;
    bool musicRecordable() const override { return true; }
    void beginMusicRecording(VgmWriter& recorder) override;
    void endMusicRecording(VgmWriter& recorder) override { recorder.mark(soundClock_); }
    void setChipVoices(uint32_t full, uint32_t silent, int percent) override { apu_.setChannelGains(full, silent, percent); }
    // Hands the synthesizer what each sound channel is doing.
    void pollMusic();

    std::unique_ptr<VideoFrame> frame_;
    gb::Cartridge cart_;
    gb::Ppu ppu_;
    gb::Apu apu_;
    gb::Sgb sgb_;
    bool color_ = false;
    gb::Model model_ = gb::Model::Auto;
    gb::Model requested_ = gb::Model::Auto;  // what was asked for, before a Color-only game took the Color
    int palette_ = gb::PaletteAuto;
    gb::Shades custom_ = gb::kDefaultCustom;
    static inline gb::Model nextModel_ = gb::Model::Auto;

    // Processor.
    uint8_t a_ = 0, f_ = 0, b_ = 0, c_ = 0, d_ = 0, e_ = 0, h_ = 0, l_ = 0;
    uint16_t sp_ = 0, pc_ = 0;
    bool ime_ = false, eiDelay_ = false, halted_ = false, haltBug_ = false, stopped_ = false;
    bool breakpoint_ = false;

    // Memory and registers.
    std::array<uint8_t, 0x8000> wram_{};
    std::array<uint8_t, 0x7F> hram_{};
    std::array<uint8_t, 0x48> extraOam_{};  // the Color's RAM at 0xFEA0-0xFEFF
    uint8_t wramBank_ = 1;
    uint8_t if_ = 0xE1, ie_ = 0;
    uint8_t p1_ = 0x30, sb_ = 0, sc_ = 0;
    uint8_t buttons_ = 0x00;  // pressed, 1 = held: right left up down a b select start
    uint16_t div_ = 0;
    uint8_t tima_ = 0, tma_ = 0, tac_ = 0;
    bool timaOverflow_ = false, timaReloaded_ = false, timaIrqNew_ = false;
    int serialCycles_ = 0;  // bits left to shift
    bool serialClock_ = false;
    uint16_t serialBit() const;
    void serialShift();
    void serialLookahead(int clocks);
    bool doubleSpeed_ = false;
    uint8_t key1_ = 0;
    // OAM DMA.
    bool dmaActive_ = false, dmaCopying_ = false;
    int dmaBusWrite_ = -1;  // a write the processor put on the DMA's bus, for its next read
    // The pause after a speed switch (see speedSwitchPause).
    bool speedHalt_ = false, apuEdgeOff_ = false;
    int divHold_ = 0, apuFreeze_ = 0, ppuAdjust_ = 0;
    uint8_t dmaDelay_ = 0, dmaSource_ = 0, dmaNextSource_ = 0, dmaIndex_ = 0, dmaReg_ = 0xFF;
    // The Color's VRAM DMA.
    uint16_t hdmaSource_ = 0, hdmaDest_ = 0;
    uint8_t hdmaLength_ = 0x7F;
    bool hdmaActive_ = false;

    uint64_t cycles_ = 0;  // M-cycles since power on
    uint8_t* flat_ = nullptr;
    // The sound chip's clock (4194304 Hz, at both speeds) since power on, for the music;
    // not part of the state, so that it only goes forward.
    uint64_t soundClock_ = 0;
    Tracer* tracer_ = nullptr;
    std::string serial_;
    std::vector<CheatPatch> romCheats_, ramCheats_;
};

}  // namespace plumnin
