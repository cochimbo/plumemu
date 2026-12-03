#include "cd_unit.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace plumpce {

namespace {

constexpr double kMasterHz = 21477272.0;
constexpr int kCddaHz = 44100;

uint8_t toBcd(int v) { return static_cast<uint8_t>((v / 10) << 4 | (v % 10)); }
int fromBcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }

// The MSM5205's steps and how each nibble moves along them.
constexpr int16_t kSteps[49] = {16,  17,  19,  21,  23,  25,  28,  31,  34,  37,  41,  45,   50,   55,   60,   66,  73,
                                80,  88,  97,  107, 118, 130, 143, 157, 173, 190, 209, 230,  253,  279,  307,  337, 371,
                                408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552};
constexpr int8_t kStepMoves[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

// The length of a command by its group (the first byte's top three bits); NEC's own
// (0xD8-0xDF) are ten bytes long.
int commandLength(uint8_t op) {
    switch (op >> 5) {
        case 0: return 6;
        case 1:
        case 2: return 10;
        case 5: return 12;
        default: return 10;
    }
}

}  // namespace

CdUnit::CdUnit() {
    formatBram();
    reset();
}

void CdUnit::formatBram() {
    bram_.fill(0);
    // "HUBM", where the BRAM ends (0x8800) and its first free byte (0x8010).
    const uint8_t header[8] = {'H', 'U', 'B', 'M', 0x00, 0x88, 0x10, 0x80};
    std::memcpy(bram_.data(), header, sizeof header);
}

void CdUnit::reset() {
    st_ = State();
    adpcmRam_.fill(0);
    cdda_.clear();
    adpcm_.clear();
    cddaTake_ = adpcmTake_ = 0;
}

// --- The registers ---

uint8_t CdUnit::read(uint32_t offset) {
    if (offset >= 0xC0) {
        // The Super System Card's signature.
        switch (offset) {
            case 0xC1: return 0xAA;
            case 0xC2: return 0x55;
            case 0xC3: return 0x00;
            case 0xC5: return 0xAA;
            case 0xC6: return 0x55;
            case 0xC7: return 0x03;
            default: return 0xFF;
        }
    }
    switch (offset & 0x0F) {
        case 0x0:
            return static_cast<uint8_t>(st_.bsy << 7 | st_.req << 6 | st_.msg << 5 | st_.cd << 4 | st_.io << 3);
        case 0x1: return st_.bus;
        case 0x2: return st_.port[2];
        case 0x3: {
            // Reading it locks the BRAM, and turns the CD audio sample to the other side.
            const uint8_t v = static_cast<uint8_t>((st_.port[3] & 0x7C) | st_.cddaSide << 1);
            st_.bramEnabled = false;
            st_.cddaSide ^= 1;
            return v;
        }
        case 0x4: return st_.port[4];
        case 0x5: return static_cast<uint8_t>(st_.cddaSide ? st_.cddaRight : st_.cddaLeft);
        case 0x6: return static_cast<uint8_t>((st_.cddaSide ? st_.cddaRight : st_.cddaLeft) >> 8);
        case 0x7: return st_.bramEnabled ? 0x80 : 0x00;
        case 0x8: {
            // The data byte, acknowledged by the reading itself.
            const uint8_t v = st_.bus;
            if (st_.phase == Phase::DataIn && st_.req) {
                setAck(true);
                setAck(false);
            }
            return v;
        }
        case 0xA: {
            const uint8_t v = st_.adpcmReadBuffer;
            st_.adpcmReadBuffer = adpcmRam_[st_.adpcmRead++];
            return v;
        }
        case 0xB: return st_.adpcmDma;
        case 0xC: return static_cast<uint8_t>(static_cast<int>(st_.adpcmEnd) | st_.adpcmPlaying << 3);
        case 0xD: return st_.adpcmLastCmd;
        case 0xF: return st_.fader;
        default: return 0x00;
    }
}

void CdUnit::write(uint32_t offset, uint8_t value) {
    if (offset >= 0xC0) return;
    const int reg = offset & 0x0F;
    switch (reg) {
        case 0x0: select(); break;
        case 0x1:
            st_.port[1] = value;
            if (st_.phase == Phase::Command || st_.phase == Phase::BusFree) st_.bus = value;
            break;
        case 0x2:
            st_.port[2] = value;
            setAck((value & 0x80) != 0);
            break;
        case 0x4:
            st_.port[4] = value;
            if (value & 0x02) {
                // The drive's reset line.
                busFree();
                st_.readLeft = 0;
                st_.waitPhase = 0;
                st_.audio = Audio::Stopped;
                lower(TransferDone | TransferReady);
            }
            break;
        case 0x7:
            if (value & 0x80) st_.bramEnabled = true;
            break;
        case 0x8: st_.adpcmAddr = static_cast<uint16_t>((st_.adpcmAddr & 0xFF00) | value); break;
        case 0x9: st_.adpcmAddr = static_cast<uint16_t>((st_.adpcmAddr & 0x00FF) | value << 8); break;
        case 0xA: adpcmRam_[st_.adpcmWrite++] = value; break;
        case 0xB: st_.adpcmDma = value; break;
        case 0xD: adpcmControl(value); break;
        case 0xE: st_.adpcmRate = value & 0x0F; break;
        case 0xF:
            st_.fader = value;
            if (!(value & 0x08)) st_.fadeCd = st_.fadeAdpcm = 0;
            break;
        default: break;
    }
}

// --- The bus ---

void CdUnit::select() {
    // Whatever was going on stops: the drive takes the next command.
    st_.readLeft = 0;
    st_.waitPhase = 0;
    st_.phase = Phase::Command;
    st_.bsy = true;
    st_.cd = true;
    st_.io = st_.msg = false;
    st_.req = true;
    st_.taken = false;
    st_.cmdLen = 0;
    lower(TransferDone | TransferReady);
}

void CdUnit::setAck(bool on) {
    if (on && !st_.ack) {
        // The host takes (or gives) the byte: the drive lets REQ go.
        if (st_.req) {
            if (st_.phase == Phase::Command && st_.cmdLen < sizeof st_.cmd) st_.cmd[st_.cmdLen++] = st_.port[1];
            st_.req = false;
            st_.taken = true;
        }
    } else if (!on && st_.ack && st_.taken) {
        st_.taken = false;
        switch (st_.phase) {
            case Phase::Command:
                if (st_.cmdLen >= commandLength(st_.cmd[0])) execute();
                else st_.req = true;
                break;
            case Phase::DataIn:
                if (++st_.dataPos < st_.dataLen) {
                    st_.bus = st_.data[st_.dataPos];
                    st_.req = true;
                } else {
                    dataDrained();
                }
                break;
            case Phase::Status:
                st_.phase = Phase::MessageIn;
                st_.msg = st_.cd = st_.io = true;
                st_.bus = 0;
                st_.req = true;
                break;
            case Phase::MessageIn: busFree(); break;
            default: break;
        }
    }
    st_.ack = on;
}

void CdUnit::dataDrained() {
    lower(TransferReady);
    if (st_.readLeft > 0) return;  // the next sector comes when the drive has it
    if (st_.reading) {
        st_.reading = false;
        st_.adpcmDma = 0;
        sendStatus(0);
        raise(TransferDone);
    } else {
        sendStatus(0);
    }
}

void CdUnit::startDataIn(int bytes) {
    st_.phase = Phase::DataIn;
    st_.io = true;
    st_.cd = st_.msg = false;
    st_.dataPos = 0;
    st_.dataLen = static_cast<uint16_t>(bytes);
    if (bytes <= 0) {
        sendStatus(0);
        return;
    }
    st_.bus = st_.data[0];
    st_.req = true;
}

void CdUnit::sendStatus(uint8_t status) {
    st_.phase = Phase::Status;
    st_.cd = st_.io = true;
    st_.msg = false;
    st_.status = status;
    st_.bus = status;
    st_.req = true;
}

void CdUnit::busFree() {
    st_.phase = Phase::BusFree;
    st_.bsy = st_.req = st_.msg = st_.cd = st_.io = false;
    st_.taken = false;
    st_.cmdLen = 0;
    st_.bus = 0;
}

int32_t CdUnit::commandLba() const {
    const uint8_t* c = st_.cmd;
    switch (c[9] & 0xC0) {
        case 0x00: return (c[3] << 16 | c[4] << 8 | c[5]) & 0x1FFFFF;
        case 0x40: return plum::msfToLba(fromBcd(c[2]), fromBcd(c[3]), fromBcd(c[4]));
        case 0x80: {
            const plum::CdImage::Track* t = disc_ ? disc_->track(fromBcd(c[2])) : nullptr;
            if (t) return t->start;
            return disc_ ? disc_->leadOut() : 0;
        }
        default: return st_.audioLba;
    }
}

int32_t CdUnit::seekClocks(int32_t from, int32_t to) const {
    // About 20 ms to move a little, half a second across the whole disc.
    const double distance = std::abs(static_cast<double>(to) - from);
    const double seconds = 0.02 + 0.48 * std::min(distance / 330000.0, 1.0);
    return static_cast<int32_t>(seconds * kMasterHz);
}

void CdUnit::execute() {
    const uint8_t* c = st_.cmd;
    st_.cmdLen = 0;
    st_.data.fill(0);
    if (!hasDisc() && c[0] != 0x03) {
        sendStatus(0x02);  // check condition: no disc
        return;
    }
    switch (c[0]) {
        case 0x00:  // TEST UNIT READY
            sendStatus(0);
            break;
        case 0x03: {  // REQUEST SENSE
            st_.data[0] = 0x70;
            st_.data[2] = hasDisc() ? 0x00 : 0x02;  // not ready
            st_.data[7] = 0x0A;
            startDataIn(std::clamp<int>(c[4] ? c[4] : 4, 1, 18));
            break;
        }
        case 0x08: {  // READ (6): its first sector and how many
            const int32_t lba = (c[1] & 0x1F) << 16 | c[2] << 8 | c[3];
            st_.audio = Audio::Stopped;
            st_.readClocks = seekClocks(st_.readLba, lba);
            st_.readLba = lba;
            st_.readLeft = c[4] ? c[4] : 256;
            st_.reading = true;
            st_.phase = Phase::DataIn;
            st_.io = true;
            st_.cd = st_.msg = false;
            st_.req = false;
            st_.dataPos = st_.dataLen = 0;
            break;
        }
        case 0xD8: {  // where CD audio starts, and whether it plays from there now
            const int32_t lba = commandLba();
            st_.readLeft = 0;
            st_.waitClocks = seekClocks(st_.audioLba, lba);
            st_.waitPhase = 1;
            st_.audioStart = st_.audioLba = lba;
            st_.audioStop = disc_->leadOut();
            st_.audioEnd = AudioEnd::Stop;
            st_.audioClocks = st_.waitClocks;
            st_.audio = c[1] ? Audio::Playing : Audio::Paused;
            st_.req = false;
            break;
        }
        case 0xD9: {  // where it stops, and what then
            st_.audioStop = commandLba();
            switch (c[1] & 3) {
                case 0: st_.audio = Audio::Stopped; break;
                case 1: st_.audioEnd = AudioEnd::Loop; st_.audio = Audio::Playing; break;
                case 2: st_.audioEnd = AudioEnd::Interrupt; st_.audio = Audio::Playing; break;
                default: st_.audioEnd = AudioEnd::Normal; st_.audio = Audio::Playing; break;
            }
            sendStatus(0);
            break;
        }
        case 0xDA:  // pause
            if (st_.audio == Audio::Playing) st_.audio = Audio::Paused;
            sendStatus(0);
            break;
        case 0xDD: {  // the subchannel's Q: what plays, and where
            const int32_t lba = st_.audioLba;
            const int ti = disc_->trackAt(lba);
            const plum::CdImage::Track* t = ti >= 0 ? &disc_->tracks()[static_cast<size_t>(ti)] : nullptr;
            st_.data[0] = st_.audio == Audio::Playing ? 0x00 : st_.audio == Audio::Paused ? 0x02 : 0x03;
            st_.data[1] = t && !t->audio ? 0x41 : 0x01;
            st_.data[2] = toBcd(t ? t->number : 0);
            st_.data[3] = toBcd(t && lba < t->start ? 0 : 1);
            int m, s, f;
            plum::lbaToMsf(t ? std::abs(lba - t->start) - plum::CdImage::kPregap : 0, m, s, f);
            st_.data[4] = toBcd(m), st_.data[5] = toBcd(s), st_.data[6] = toBcd(f);
            plum::lbaToMsf(lba, m, s, f);
            st_.data[7] = toBcd(m), st_.data[8] = toBcd(s), st_.data[9] = toBcd(f);
            startDataIn(10);
            break;
        }
        case 0xDE: {  // the table of contents
            int m, s, f;
            switch (c[1]) {
                case 0:  // the first and last tracks
                    st_.data[0] = toBcd(disc_->firstTrack());
                    st_.data[1] = toBcd(disc_->lastTrack());
                    startDataIn(2);
                    break;
                case 1:  // where the disc ends
                    plum::lbaToMsf(disc_->leadOut(), m, s, f);
                    st_.data[0] = toBcd(m), st_.data[1] = toBcd(s), st_.data[2] = toBcd(f);
                    startDataIn(3);
                    break;
                case 2: {  // where a track starts, and whether it is data
                    const int number = fromBcd(c[2]);
                    const plum::CdImage::Track* t = disc_->track(number);
                    plum::lbaToMsf(t ? t->start : disc_->leadOut(), m, s, f);
                    st_.data[0] = toBcd(m), st_.data[1] = toBcd(s), st_.data[2] = toBcd(f);
                    st_.data[3] = t && !t->audio ? 0x04 : 0x00;
                    startDataIn(4);
                    break;
                }
                default: sendStatus(0x02); break;
            }
            break;
        }
        default: sendStatus(0x02); break;
    }
}

// --- Time ---

void CdUnit::run(int64_t clocks) {
    runDrive(clocks);
    runAudio(clocks);
    runAdpcm(clocks);
    runFader(clocks);
}

void CdUnit::runDrive(int64_t clocks) {
    if (st_.waitPhase) {
        st_.waitClocks -= static_cast<int32_t>(clocks);
        if (st_.waitClocks <= 0) {
            st_.waitPhase = 0;
            sendStatus(0);
        }
    }
    if (st_.readLeft > 0) {
        st_.readClocks -= static_cast<int32_t>(clocks);
        if (st_.readClocks <= 0 && st_.dataPos >= st_.dataLen && disc_) {
            // The next sector is in the buffer: out it goes.
            disc_->readData(st_.readLba, st_.data.data());
            ++st_.readLba;
            --st_.readLeft;
            st_.readClocks += kSectorClocks;
            if (st_.readClocks < 0) st_.readClocks = 0;
            startDataIn(2048);
            raise(TransferReady);
        }
    }
    // The ADPCM's DMA takes the bytes as they come, acknowledging them itself.
    if ((st_.adpcmDma & 0x03) && st_.phase == Phase::DataIn && st_.req && st_.reading) {
        while (st_.dataPos < st_.dataLen) adpcmRam_[st_.adpcmWrite++] = st_.data[st_.dataPos++];
        st_.req = false;
        dataDrained();
    }
}

void CdUnit::runAudio(int64_t clocks) {
    st_.audioClocks -= static_cast<int32_t>(clocks);
    while (st_.audioClocks <= 0) {
        st_.audioClocks += kSectorClocks;
        // A sector's worth of CD audio (588 stereo samples), silence unless it plays.
        const size_t at = cdda_.size();
        cdda_.resize(at + 588 * 2, 0);
        if (st_.audio != Audio::Playing || !hasDisc()) continue;
        const int ti = disc_->trackAt(st_.audioLba);
        if (ti >= 0 && disc_->tracks()[static_cast<size_t>(ti)].audio) {
            disc_->readSector(st_.audioLba, sector_.data());
            for (size_t i = 0; i < 588 * 2; ++i)
                cdda_[at + i] = static_cast<int16_t>(sector_[i * 2] | sector_[i * 2 + 1] << 8);
            st_.cddaLeft = cdda_[at + 588 * 2 - 2];
            st_.cddaRight = cdda_[at + 588 * 2 - 1];
        }
        if (++st_.audioLba >= st_.audioStop) {
            switch (st_.audioEnd) {
                case AudioEnd::Loop: st_.audioLba = st_.audioStart; break;
                case AudioEnd::Interrupt:
                    st_.audio = Audio::Stopped;
                    raise(TransferDone);
                    break;
                default: st_.audio = Audio::Stopped; break;
            }
        }
    }
}

void CdUnit::adpcmControl(uint8_t value) {
    const uint8_t last = st_.adpcmLastCmd;
    st_.adpcmLastCmd = value;
    if (value & 0x80) {
        st_.adpcmAddr = st_.adpcmRead = st_.adpcmWrite = 0;
        st_.adpcmLength = 0;
        st_.adpcmPlaying = false;
        st_.adpcmHalf = st_.adpcmEnd = false;
        st_.adpcmNibble = 0;
        st_.adpcmSignal = 0;
        st_.adpcmStep = 0;
        lower(AdpcmHalf | AdpcmEnd);
        return;
    }
    if ((value & 0x02) && !(last & 0x02)) st_.adpcmWrite = static_cast<uint16_t>(st_.adpcmAddr - (value & 0x01 ? 0 : 1));
    if ((value & 0x08) && !(last & 0x08)) {
        st_.adpcmRead = static_cast<uint16_t>(st_.adpcmAddr - (value & 0x04 ? 0 : 1));
        st_.adpcmReadBuffer = adpcmRam_[st_.adpcmRead++];
    }
    if (value & 0x10) {
        st_.adpcmLength = st_.adpcmAddr;
        st_.adpcmEnd = false;
    }
    if ((value & 0x40) && !(last & 0x40)) {
        // Playing from the read address, for the length set.
        st_.adpcmPlaying = true;
        st_.adpcmNibble = 0;
        st_.adpcmSignal = 0;
        st_.adpcmStep = 0;
        st_.adpcmHalf = st_.adpcmEnd = false;
        lower(AdpcmHalf | AdpcmEnd);
    } else if (!(value & 0x40) && (last & 0x40)) {
        st_.adpcmPlaying = false;
    }
}

void CdUnit::adpcmDecode(int nibble) {
    const int step = kSteps[st_.adpcmStep];
    int diff = ((nibble & 7) * 2 + 1) * step / 8;
    if (nibble & 8) diff = -diff;
    st_.adpcmSignal = static_cast<int16_t>(std::clamp(st_.adpcmSignal + diff, -2048, 2047));
    st_.adpcmStep = static_cast<uint8_t>(std::clamp(st_.adpcmStep + kStepMoves[nibble & 7], 0, 48));
}

void CdUnit::runAdpcm(int64_t clocks) {
    const int32_t perSample = static_cast<int32_t>(kMasterHz * (16 - st_.adpcmRate) / 32000.0);
    st_.adpcmClocks -= static_cast<int32_t>(clocks);
    while (st_.adpcmClocks <= 0) {
        st_.adpcmClocks += perSample;
        if (!st_.adpcmPlaying) {
            adpcm_.push_back(0);
            continue;
        }
        int nibble;
        if (!st_.adpcmNibble) {
            st_.adpcmByte = adpcmRam_[st_.adpcmRead];
            nibble = st_.adpcmByte >> 4;
            st_.adpcmNibble = 1;
        } else {
            nibble = st_.adpcmByte & 0x0F;
            st_.adpcmNibble = 0;
            ++st_.adpcmRead;
            // A byte played: the length counts down, with an interrupt halfway and one at the end.
            if (st_.adpcmLength > 0) --st_.adpcmLength;
            if (st_.adpcmLength == 0) {
                st_.adpcmEnd = true;
                lower(AdpcmHalf);
                raise(AdpcmEnd);
                if (st_.adpcmLastCmd & 0x20) st_.adpcmPlaying = false;
            } else if (st_.adpcmLength < 0x8000 && !st_.adpcmHalf) {
                st_.adpcmHalf = true;
                raise(AdpcmHalf);
            }
        }
        adpcmDecode(nibble);
        adpcm_.push_back(st_.adpcmSignal);
    }
}

void CdUnit::runFader(int64_t clocks) {
    if (!(st_.fader & 0x08)) return;
    const double seconds = st_.fader & 0x04 ? 2.5 : 6.0;
    const double step = static_cast<double>(clocks) / (seconds * kMasterHz);
    double& fade = st_.fader & 0x02 ? st_.fadeAdpcm : st_.fadeCd;
    fade = std::min(1.0, fade + step);
}

void CdUnit::mixInto(std::vector<int16_t>& samples, size_t frames, int sampleRate) {
    if (frames == 0 || sampleRate <= 0 || samples.size() < frames * 2) {
        cdda_.clear();
        adpcm_.clear();
        return;
    }
    const double cdVolume = 0.5 * (1.0 - st_.fadeCd);
    const double adpcmVolume = 6.0 * (1.0 - st_.fadeAdpcm);
    const double cdStep = static_cast<double>(kCddaHz) / sampleRate;
    const double adpcmStep = kMasterHz / (kMasterHz * (16 - st_.adpcmRate) / 32000.0) / sampleRate;
    const size_t cdFrames = cdda_.size() / 2;
    int16_t* out = samples.data() + samples.size() - frames * 2;
    for (size_t i = 0; i < frames; ++i) {
        double l = 0, r = 0;
        const size_t c = static_cast<size_t>(cddaTake_);
        if (c < cdFrames) {
            l += cdda_[c * 2] * cdVolume;
            r += cdda_[c * 2 + 1] * cdVolume;
        }
        const size_t a = static_cast<size_t>(adpcmTake_);
        if (a < adpcm_.size()) {
            l += adpcm_[a] * adpcmVolume;
            r += adpcm_[a] * adpcmVolume;
        }
        cddaTake_ += cdStep;
        adpcmTake_ += adpcmStep;
        out[i * 2] = static_cast<int16_t>(std::clamp(out[i * 2] + l, -32768.0, 32767.0));
        out[i * 2 + 1] = static_cast<int16_t>(std::clamp(out[i * 2 + 1] + r, -32768.0, 32767.0));
    }
    // What was played goes; what is left plays at the start of the next frame.
    const size_t cdUsed = std::min(cdFrames, static_cast<size_t>(cddaTake_));
    cdda_.erase(cdda_.begin(), cdda_.begin() + static_cast<std::ptrdiff_t>(cdUsed * 2));
    cddaTake_ -= static_cast<double>(cdUsed);
    const size_t adpcmUsed = std::min(adpcm_.size(), static_cast<size_t>(adpcmTake_));
    adpcm_.erase(adpcm_.begin(), adpcm_.begin() + static_cast<std::ptrdiff_t>(adpcmUsed));
    adpcmTake_ -= static_cast<double>(adpcmUsed);
    // Never more than a few frames behind (after a stall, or a change of the sample rate).
    if (cdda_.size() > 4096 * 2) cdda_.erase(cdda_.begin(), cdda_.end() - 4096 * 2);
    if (adpcm_.size() > 4096) adpcm_.erase(adpcm_.begin(), adpcm_.end() - 4096);
    if (cddaTake_ > 1) cddaTake_ = 0;
    if (adpcmTake_ > 1) adpcmTake_ = 0;
}

// --- The Arcade Card ---

void ArcadeCard::reset() {
    for (Port& p : ports_) p = Port();
    shift_ = 0;
    shiftAmount_ = rotate_ = 0;
}

uint32_t ArcadeCard::address(const Port& p) const {
    uint32_t a = p.base;
    if (p.control & 0x02) a += p.control & 0x08 ? static_cast<uint32_t>(static_cast<int16_t>(p.offset)) : p.offset;
    return a & (kRamSize - 1);
}

void ArcadeCard::advance(Port& p) {
    if (!(p.control & 0x01)) return;
    if (p.control & 0x10) p.base = (p.base + p.increment) & 0xFFFFFF;
    else p.offset = static_cast<uint16_t>(p.offset + p.increment);
}

void ArcadeCard::addOffset(Port& p) {
    const uint32_t off = p.control & 0x08 ? static_cast<uint32_t>(static_cast<int16_t>(p.offset)) : p.offset;
    p.base = (p.base + off) & 0xFFFFFF;
}

uint8_t ArcadeCard::readPort(int port) {
    used_ = true;
    Port& p = ports_[port & 3];
    const uint8_t v = ram_[address(p)];
    advance(p);
    return v;
}

void ArcadeCard::writePort(int port, uint8_t value) {
    used_ = true;
    Port& p = ports_[port & 3];
    ram_[address(p)] = value;
    advance(p);
}

uint8_t ArcadeCard::read(uint32_t offset) {
    if (offset < 0x40) {
        Port& p = ports_[(offset >> 4) & 3];
        switch (offset & 0x0F) {
            case 0x0:
            case 0x1: return readPort(static_cast<int>(offset >> 4));
            case 0x2: return static_cast<uint8_t>(p.base);
            case 0x3: return static_cast<uint8_t>(p.base >> 8);
            case 0x4: return static_cast<uint8_t>(p.base >> 16);
            case 0x5: return static_cast<uint8_t>(p.offset);
            case 0x6: return static_cast<uint8_t>(p.offset >> 8);
            case 0x7: return static_cast<uint8_t>(p.increment);
            case 0x8: return static_cast<uint8_t>(p.increment >> 8);
            case 0x9: return p.control;
            default: return 0xFF;
        }
    }
    switch (offset) {
        case 0xE0:
        case 0xE1:
        case 0xE2:
        case 0xE3: return static_cast<uint8_t>(shift_ >> (8 * (offset - 0xE0)));
        case 0xE4: return shiftAmount_;
        case 0xE5: return rotate_;
        case 0xFE: return 0x10;  // its version
        case 0xFF: return 0x51;  // "an Arcade Card is here"
        default: return 0xFF;
    }
}

void ArcadeCard::write(uint32_t offset, uint8_t value) {
    if (offset < 0x40) {
        Port& p = ports_[(offset >> 4) & 3];
        switch (offset & 0x0F) {
            case 0x0:
            case 0x1: writePort(static_cast<int>(offset >> 4), value); break;
            case 0x2: p.base = (p.base & 0xFFFF00) | value; break;
            case 0x3: p.base = (p.base & 0xFF00FF) | static_cast<uint32_t>(value) << 8; break;
            case 0x4: p.base = (p.base & 0x00FFFF) | static_cast<uint32_t>(value) << 16; break;
            case 0x5:
                p.offset = static_cast<uint16_t>((p.offset & 0xFF00) | value);
                if ((p.control & 0x60) == 0x20) addOffset(p);
                break;
            case 0x6:
                p.offset = static_cast<uint16_t>((p.offset & 0x00FF) | value << 8);
                if ((p.control & 0x60) == 0x40) addOffset(p);
                break;
            case 0x7: p.increment = static_cast<uint16_t>((p.increment & 0xFF00) | value); break;
            case 0x8: p.increment = static_cast<uint16_t>((p.increment & 0x00FF) | value << 8); break;
            case 0x9: p.control = value & 0x7F; break;
            case 0xA:
                if ((p.control & 0x60) == 0x60) addOffset(p);
                break;
            default: break;
        }
        return;
    }
    switch (offset) {
        case 0xE0:
        case 0xE1:
        case 0xE2:
        case 0xE3: {
            const int sh = 8 * static_cast<int>(offset - 0xE0);
            shift_ = (shift_ & ~(0xFFu << sh)) | static_cast<uint32_t>(value) << sh;
            break;
        }
        case 0xE4: {
            // A signed four-bit amount: left by 1-7, right by 1-8.
            shiftAmount_ = value & 0x0F;
            if (shiftAmount_ & 0x08) shift_ >>= 16 - shiftAmount_;
            else if (shiftAmount_) shift_ <<= shiftAmount_;
            break;
        }
        case 0xE5: {
            rotate_ = value & 0x0F;
            if (rotate_ & 0x08) {
                const int n = 16 - rotate_;
                shift_ = shift_ >> n | shift_ << (32 - n);
            } else if (rotate_) {
                shift_ = shift_ << rotate_ | shift_ >> (32 - rotate_);
            }
            break;
        }
        default: break;
    }
}

}  // namespace plumpce
