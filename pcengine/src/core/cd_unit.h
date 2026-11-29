// The PC Engine's CD-ROM² unit, as the System Card sees it through the registers at
// 0x1FF800-0x1FF80F: the drive on its SCSI-like bus (commands in, sectors and status
// out, two interrupts), CD audio, the ADPCM chip (the OKI MSM5205) with its 64 KB of RAM
// and its DMA from the drive, the fader, and the 2 KB of battery-backed RAM (BRAM) the
// games save in. The 64 KB of CD RAM and the Super CD-ROM²'s 192 KB are plain memory in
// PcEngine; the Arcade Card is ArcadeCard.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/cd_image.h"

namespace plumpce {

class CdUnit {
public:
    static constexpr int kBramSize = 0x800;
    static constexpr int kAdpcmRamSize = 0x10000;
    // Master clocks a CD sector takes at the drive's speed (75 a second).
    static constexpr int kSectorClocks = 21477272 / 75;

    // The interrupt bits of 0x1802 (enabled) and 0x1803 (raised).
    enum Irq : uint8_t { AdpcmHalf = 0x04, AdpcmEnd = 0x08, TransferDone = 0x20, TransferReady = 0x40 };

    // The bus's phases: no command, the command's bytes coming in, data going out, the
    // status byte, the message byte.
    enum class Phase : uint8_t { BusFree, Command, DataIn, Status, MessageIn };
    enum class Audio : uint8_t { Stopped, Playing, Paused };
    // What CD audio does at its end (0xD9's mode).
    enum class AudioEnd : uint8_t { Stop, Loop, Interrupt, Normal };

    CdUnit();

    // The disc in the drive (nullptr: none); the unit does not own it.
    void insert(plum::CdImage* disc) { disc_ = disc; }
    bool hasDisc() const { return disc_ && disc_->loaded(); }

    void reset();  // as at power on, but the BRAM keeps what it holds

    // The registers at 0x1800-0x18FF of the I/O page: `offset` from 0x1800.
    uint8_t read(uint32_t offset);
    void write(uint32_t offset, uint8_t value);

    // Moves on `clocks` master clocks: the drive's seeks and sectors, CD audio and ADPCM.
    void run(int64_t clocks);
    // The CD's interrupt line (the HuC6280's IRQ2).
    bool irq() const { return (st_.port[2] & st_.port[3] & 0x7C) != 0; }

    // The BRAM, at 0xF7:0000-07FF while it is unlocked (0x1807 bit 7, until 0x1803 is read).
    bool bramEnabled() const { return st_.bramEnabled; }
    std::array<uint8_t, kBramSize>& bram() { return bram_; }
    bool bramChanged() const { return bramChanged_; }
    void clearBramChanged() { bramChanged_ = false; }
    void writeBram(uint32_t offset, uint8_t value) {
        if (bram_[offset & (kBramSize - 1)] != value) bramChanged_ = true;
        bram_[offset & (kBramSize - 1)] = value;
    }
    // An empty BRAM as the System Card formats it.
    void formatBram();

    // Adds the frame's CD audio and ADPCM to `samples` (stereo at `sampleRate`, the last
    // `frames` of them, which the PSG made for the same time).
    void mixInto(std::vector<int16_t>& samples, size_t frames, int sampleRate);

    // The tests' view.
    Phase phase() const { return st_.phase; }
    Audio audio() const { return st_.audio; }
    int32_t audioLba() const { return st_.audioLba; }
    bool adpcmPlaying() const { return st_.adpcmPlaying; }
    std::array<uint8_t, kAdpcmRamSize>& adpcmRam() { return adpcmRam_; }

    template <class Ar>
    void serialize(Ar& ar) {
        State& s = st_;
        ar(s.port, s.bus, s.bsy, s.req, s.msg, s.cd, s.io, s.ack, s.taken, s.phase, s.cmd, s.cmdLen, s.data, s.dataPos,
           s.dataLen, s.status, s.readLba, s.readLeft, s.readClocks, s.reading, s.waitClocks, s.waitPhase, s.audio, s.audioEnd,
           s.audioLba, s.audioStart, s.audioStop, s.audioClocks, s.cddaLeft, s.cddaRight, s.cddaSide, s.bramEnabled,
           s.adpcmAddr, s.adpcmRead, s.adpcmWrite, s.adpcmLength, s.adpcmLastCmd, s.adpcmRate, s.adpcmDma,
           s.adpcmPlaying, s.adpcmNibble, s.adpcmByte, s.adpcmReadBuffer, s.adpcmSignal, s.adpcmStep, s.adpcmClocks,
           s.adpcmHalf, s.adpcmEnd, s.fader, s.fadeClocks, s.fadeCd, s.fadeAdpcm);
        ar(bram_, adpcmRam_);
        if constexpr (Ar::kLoading) {
            cdda_.clear();
            adpcm_.clear();
            cddaTake_ = adpcmTake_ = 0;
        }
    }

private:
    struct State {
        uint8_t port[16] = {};
        // The bus: its data byte and its lines (the host's ACK among them).
        uint8_t bus = 0;
        bool bsy = false, req = false, msg = false, cd = false, io = false, ack = false;
        bool taken = false;  // the host took the byte REQ offered; on to the next once it lets ACK go
        Phase phase = Phase::BusFree;
        uint8_t cmd[16] = {};
        uint8_t cmdLen = 0;
        std::array<uint8_t, 2048> data{};  // a sector, or a command's answer
        uint16_t dataPos = 0, dataLen = 0;
        uint8_t status = 0;
        // A READ: the next sector, how many are left, and the clocks to it.
        int32_t readLba = 0;
        int32_t readLeft = 0;
        int32_t readClocks = 0;
        bool reading = false;  // a READ's sectors are going out
        // A command that answers after a seek (0xD8): the clocks to its status.
        int32_t waitClocks = 0;
        uint8_t waitPhase = 0;  // 1: then the status
        Audio audio = Audio::Stopped;
        AudioEnd audioEnd = AudioEnd::Stop;
        int32_t audioLba = 0, audioStart = 0, audioStop = 0;
        int32_t audioClocks = 0;
        int16_t cddaLeft = 0, cddaRight = 0;  // the sample playing now (0x1805-0x1806)
        uint8_t cddaSide = 0;                 // 0x1803 bit 1: which of them they show
        bool bramEnabled = false;
        // ADPCM.
        uint16_t adpcmAddr = 0, adpcmRead = 0, adpcmWrite = 0;
        int32_t adpcmLength = 0;
        uint8_t adpcmLastCmd = 0;
        uint8_t adpcmRate = 0;  // 0x180E: 32 kHz / (16 - rate)
        uint8_t adpcmDma = 0;   // 0x180B
        bool adpcmPlaying = false;
        uint8_t adpcmNibble = 0;  // 1: the byte's low nibble is next
        uint8_t adpcmByte = 0;
        uint8_t adpcmReadBuffer = 0;
        int16_t adpcmSignal = 0;  // 12 bits
        uint8_t adpcmStep = 0;
        int32_t adpcmClocks = 0;
        bool adpcmHalf = false, adpcmEnd = false;
        // The fader (0x180F) and how far it has faded each source, 0 (full) to 1 (silent).
        uint8_t fader = 0;
        int32_t fadeClocks = 0;
        double fadeCd = 0, fadeAdpcm = 0;
    };

    // The bus.
    void select();
    void setAck(bool on);
    void execute();
    void startDataIn(int bytes);
    void dataDrained();  // the host has read the whole buffer
    void sendStatus(uint8_t status);
    void busFree();
    void raise(uint8_t bits) { st_.port[3] |= bits; }
    void lower(uint8_t bits) { st_.port[3] = static_cast<uint8_t>(st_.port[3] & ~bits); }
    // The LBA a 0xD8/0xD9 command names: by LBA, by time (BCD) or by track (BCD).
    int32_t commandLba() const;
    int32_t seekClocks(int32_t from, int32_t to) const;
    void runDrive(int64_t clocks);
    void runAudio(int64_t clocks);
    void runAdpcm(int64_t clocks);
    void runFader(int64_t clocks);
    void adpcmControl(uint8_t value);
    void adpcmDecode(int nibble);

    State st_;
    std::array<uint8_t, kBramSize> bram_{};
    std::array<uint8_t, kAdpcmRamSize> adpcmRam_{};
    bool bramChanged_ = false;
    plum::CdImage* disc_ = nullptr;
    // The frame's sound so far: CD audio (stereo, 44.1 kHz) and ADPCM (at its rate).
    std::vector<int16_t> cdda_, adpcm_;
    double cddaTake_ = 0, adpcmTake_ = 0;  // where the next output sample reads them
    std::array<uint8_t, plum::CdImage::kSectorSize> sector_{};
};

// The Arcade Card: 2 MB of RAM that the games reach through four ports (0x1A00-0x1A3F),
// each an address that moves on by itself, mapped at banks 0x40-0x43; and a 32-bit shifter
// (0x1AE0-0x1AE5). It brings the Super CD-ROM²'s RAM too.
class ArcadeCard {
public:
    static constexpr uint32_t kRamSize = 0x200000;

    ArcadeCard() : ram_(kRamSize, 0) {}
    void reset();

    // Its registers, `offset` from 0x1A00 (0x00-0xFF).
    uint8_t read(uint32_t offset);
    void write(uint32_t offset, uint8_t value);
    // Bank 0x40 + port, at any address of it.
    uint8_t readPort(int port);
    void writePort(int port, uint8_t value);
    // Used since power on: only then do savestates carry its RAM.
    bool used() const { return used_; }

    template <class Ar>
    void serialize(Ar& ar) {
        for (Port& p : ports_) ar(p.base, p.offset, p.increment, p.control);
        ar(shift_, shiftAmount_, rotate_, used_);
        if (used_) ar(ram_);
    }

private:
    struct Port {
        uint32_t base = 0;  // 24 bits
        uint16_t offset = 0, increment = 0;
        uint8_t control = 0;
    };
    uint32_t address(const Port& p) const;
    void advance(Port& p);
    void addOffset(Port& p);

    Port ports_[4];
    uint32_t shift_ = 0;
    uint8_t shiftAmount_ = 0, rotate_ = 0;
    bool used_ = false;
    std::vector<uint8_t> ram_;
};

}  // namespace plumpce
