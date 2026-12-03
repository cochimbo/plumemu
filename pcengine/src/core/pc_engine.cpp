#include "pc_engine.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "core/i18n.h"
#include "miniz.h"

namespace plumpce {

namespace {

uint8_t reverseBits(uint8_t v) {
    v = static_cast<uint8_t>((v & 0xF0) >> 4 | (v & 0x0F) << 4);
    v = static_cast<uint8_t>((v & 0xCC) >> 2 | (v & 0x33) << 2);
    return static_cast<uint8_t>((v & 0xAA) >> 1 | (v & 0x55) << 1);
}

constexpr uint32_t kRomSize384 = 0x60000;
constexpr uint32_t kStreetFighterSize = 0x280000;

}  // namespace

// Up to 4 MB: a CD game's RAMs, and the Arcade Card's 2 MB once a game uses it.
const PcEngine::StateFormat PcEngine::kStateFormat{0x45504C50 /* "PLPE" */, 1, 4u << 20, 0};

PcEngine::PcEngine() : frame_(std::make_unique<plum::VideoFrame>()) {
    vce_.reset();
    vdc_.reset();
    psg_.reset();
}

bool PcEngine::loadRom(std::vector<uint8_t> data, std::string* error) {
    if (data.size() % 0x2000 == 512) data.erase(data.begin(), data.begin() + 512);  // a copier's header
    if (data.size() < 0x2000 || data.size() > kStreetFighterSize) {
        if (error) *error = plum::tr("no es una HuCard de PC Engine");
        return false;
    }
    // The reset vector is in bank 0's last bytes, and points into 0xE000-0xFFFF (MPR7's
    // page). Reversed, it is a TurboGrafx-16 card's.
    const uint8_t high = data[0x1FFF];
    reversed_ = high < 0xE0 && reverseBits(high) >= 0xE0;
    if (reversed_)
        for (uint8_t& b : data) b = reverseBits(b);
    rom_ = std::move(data);
    romCrc_ = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, rom_.data(), rom_.size()));
    disc_.reset();
    discCrc_ = 0;
    cd_.insert(nullptr);
    cdRam_.clear();
    superRam_.clear();
    streetFighter_ = rom_.size() > 0x100000;
    uint32_t banks = 1;
    while (banks * 0x2000 < rom_.size()) banks <<= 1;
    romBanks_ = banks;
    powerCycle();
    return true;
}

bool PcEngine::loadCd(std::vector<uint8_t> systemCard, std::unique_ptr<plum::CdImage> disc, std::string* error) {
    if (!disc || !disc->loaded()) {
        if (error) *error = plum::tr("no hay disco");
        return false;
    }
    if (!loadRom(std::move(systemCard), error)) return false;
    disc_ = std::move(disc);
    discCrc_ = disc_->identity();
    cd_.insert(disc_.get());
    cdRam_.assign(0x10000, 0);
    superRam_.assign(0x30000, 0);
    powerCycle();
    return true;
}

std::vector<uint8_t> PcEngine::saveData() const {
    const auto& b = const_cast<CdUnit&>(cd_).bram();
    return std::vector<uint8_t>(b.begin(), b.end());
}

void PcEngine::setSaveData(const std::vector<uint8_t>& data) {
    auto& b = cd_.bram();
    if (data.size() >= 4 && std::memcmp(data.data(), "HUBM", 4) == 0)
        for (size_t i = 0; i < b.size() && i < data.size(); ++i) b[i] = data[i];
    cd_.clearBramChanged();
}

uint8_t PcEngine::romRead(uint32_t address) const {
    const uint32_t bank = address >> 13, offset = address & 0x1FFF;
    uint32_t at = 0;
    if (streetFighter_) {
        // The first 512 KB fixed, the rest in 512 KB banks at 0x40-0x7F.
        at = bank < 0x40 ? address : 0x80000u + sf2Bank_ * 0x80000u + (address - 0x80000u);
    } else if (rom_.size() == kRomSize384) {
        // 384 KB: the first 256 KB at banks 0x00-0x3F (twice), the last 128 KB at 0x40-0x7F.
        at = bank < 0x40 ? (bank & 0x1F) * 0x2000u + offset : 0x40000u + (bank & 0x0F) * 0x2000u + offset;
    } else {
        at = (bank % romBanks_) * 0x2000u + offset;
    }
    return at < rom_.size() ? rom_[at] : 0xFF;
}

uint8_t PcEngine::read(uint32_t address) {
    const uint32_t bank = address >> 13;
    if (cdMode()) {
        // The CD's memories: the Arcade Card's ports, the Super CD-ROM²'s RAM, the CD's RAM, the BRAM.
        if (bank >= 0x40 && bank <= 0x43) return arcade_.readPort(static_cast<int>(bank - 0x40));
        if (bank >= 0x68 && bank < 0x80) return superRam_[address - 0x68 * 0x2000];
        if (bank >= 0x80 && bank < 0x88) return cdRam_[address - 0x80 * 0x2000];
        if (bank == 0xF7) return cd_.bramEnabled() ? cd_.bram()[address & 0x7FF] : 0xFF;
    }
    if (bank < 0x80) return romRead(address);
    if (bank >= 0xF8 && bank <= 0xFB) {
        if (onRam) onRam(static_cast<uint16_t>(address & 0x1FFF), ram_[address & 0x1FFF], false);
        return ram_[address & 0x1FFF];
    }
    if (bank == 0xFF) {
        const uint32_t offset = address & 0x1FFF;
        if (offset < 0x0400) return vdc_.read(offset);
        if (offset < 0x0800) return vce_.read(offset);
        if (offset >= 0x1000 && offset < 0x1400) return pads_.read();
        if (cdMode() && offset >= 0x1800 && offset < 0x1C00) {
            const uint8_t v = offset >= 0x1A00 ? (offset < 0x1B00 ? arcade_.read(offset - 0x1A00) : 0xFF) : cd_.read(offset & 0xFF);
            cpu_.setIrq(HuC6280::Irq2, cd_.irq());
            return v;
        }
        return 0xFF;  // the CD's registers (0x1800), with no CD
    }
    return 0xFF;
}

void PcEngine::write(uint32_t address, uint8_t value) {
    const uint32_t bank = address >> 13;
    if (cdMode()) {
        if (bank >= 0x40 && bank <= 0x43) return arcade_.writePort(static_cast<int>(bank - 0x40), value);
        if (bank >= 0x68 && bank < 0x80) {
            superRam_[address - 0x68 * 0x2000] = value;
            return;
        }
        if (bank >= 0x80 && bank < 0x88) {
            cdRam_[address - 0x80 * 0x2000] = value;
            return;
        }
        if (bank == 0xF7) {
            if (cd_.bramEnabled() && (address & 0x1FFF) < 0x800) cd_.writeBram(address, value);
            return;
        }
        if (bank == 0xFF && (address & 0x1FFF) >= 0x1800 && (address & 0x1FFF) < 0x1C00) {
            const uint32_t offset = address & 0x1FFF;
            if (offset >= 0x1A00) {
                if (offset < 0x1B00) arcade_.write(offset - 0x1A00, value);
            } else {
                cd_.write(offset & 0xFF, value);
            }
            cpu_.setIrq(HuC6280::Irq2, cd_.irq());
            return;
        }
    }
    if (bank < 0x80) {
        if (streetFighter_ && (address & 0x1FFC) == 0x1FF0) sf2Bank_ = address & 3;
        return;
    }
    if (bank >= 0xF8 && bank <= 0xFB) {
        ram_[address & 0x1FFF] = value;
        if (onRam) onRam(static_cast<uint16_t>(address & 0x1FFF), value, true);
        return;
    }
    if (bank == 0xFF) {
        const uint32_t offset = address & 0x1FFF;
        if (offset < 0x0400) vdc_.write(offset, value);
        else if (offset < 0x0800) vce_.write(offset, value);
        else if (offset < 0x0C00) {
            flushPsg();
            psg_.write(offset, value);
            if (onPsgWrite) onPsgWrite(static_cast<uint8_t>(offset & 0x0F), value, soundClock_);
        } else if (offset >= 0x1000 && offset < 0x1400) pads_.write(value);
    }
}

void PcEngine::reset() {
    cpu_.reset();
    psg_.reset();
    pads_.reset();
    cd_.reset();
    arcade_.reset();
    sf2Bank_ = 0;
    forgetLoadedThumbnail();
}

void PcEngine::powerCycle() {
    std::memset(ram_, 0, sizeof ram_);
    std::fill(cdRam_.begin(), cdRam_.end(), uint8_t{0});
    std::fill(superRam_.begin(), superRam_.end(), uint8_t{0});
    vce_.reset();
    vdc_.reset();
    lineClocks_ = 0;
    psgClocks_ = 0;
    reset();
}

void PcEngine::runFrame() {
    if (!loaded()) return;
    plum::VideoFrame* frame = drawing_ ? frame_.get() : nullptr;
    const size_t samplesBefore = psg_.samples().size();
    vdc_.startFrame();
    const int lines = vce_.linesPerFrame();
    for (int line = 0; line < lines; ++line) {
        vdc_.startLine();
        cpu_.setIrq(HuC6280::Irq1, vdc_.irq());
        lineClocks_ += kLineClocks;
        while (lineClocks_ > 0) {
            const int clocks = cpu_.step();
            lineClocks_ -= clocks;
            psgClocks_ += clocks;
            cpu_.setIrq(HuC6280::Irq1, vdc_.irq());
        }
        if (cdMode()) {
            cd_.run(kLineClocks);
            cpu_.setIrq(HuC6280::Irq2, cd_.irq());
        }
        vdc_.renderLine(line, frame);
        cpu_.setIrq(HuC6280::Irq1, vdc_.irq());
    }
    flushPsg();
    if (cdMode()) cd_.mixInto(psg_.samples(), (psg_.samples().size() - samplesBefore) / 2, psg_.sampleRate());
    for (const plum::CheatPatch& c : cheats_)
        if (c.address < kRamSize && (c.compare < 0 || ram_[c.address] == c.compare)) ram_[c.address] = static_cast<uint8_t>(c.value);
    if (frame) frame->frameNumber = frames_;
    ++frames_;
}

uint32_t PcEngine::checksum() { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_, sizeof ram_)); }

std::vector<uint8_t> PcEngine::achievementsHashData() {
    if (!cdMode()) return rom_;
    // As RetroAchievements hashes a CD: the title at the end of the header in the data
    // track's second sector, then the boot program it points to.
    const plum::CdImage::Track* track = nullptr;
    for (const plum::CdImage::Track& t : disc_->tracks())
        if (!t.audio) {
            track = &t;
            break;
        }
    if (!track) return {};
    uint8_t sector[2048];
    disc_->readData(track->start + 1, sector);
    if (std::memcmp(sector + 32, "PC Engine CD-ROM SYSTEM", 23) != 0) return {};
    std::vector<uint8_t> data(sector + 106, sector + 128);
    const int32_t first = sector[0] << 16 | sector[1] << 8 | sector[2];
    for (int i = 0; i < sector[3]; ++i) {
        uint8_t program[2048];
        disc_->readData(track->start + first + i, program);
        data.insert(data.end(), program, program + sizeof program);
    }
    return data;
}

uint32_t PcEngine::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    // RetroAchievements' map: the RAM, then on a CD the CD's RAM, the Super CD-ROM²'s and the BRAM.
    uint32_t n = 0;
    for (; n < count; ++n) {
        uint32_t a = address + n;
        if (a < kRamSize) {
            buffer[n] = ram_[a];
            continue;
        }
        if (!cdMode()) break;
        a -= kRamSize;
        if (a < cdRam_.size()) {
            buffer[n] = cdRam_[a];
            continue;
        }
        a -= static_cast<uint32_t>(cdRam_.size());
        if (a < superRam_.size()) {
            buffer[n] = superRam_[a];
            continue;
        }
        a -= static_cast<uint32_t>(superRam_.size());
        if (a < CdUnit::kBramSize) {
            buffer[n] = cd_.bram()[a];
            continue;
        }
        break;
    }
    return n;
}

std::string PcEngine::stateError(StateError e) const {
    switch (e) {
        case StateError::NotAState: return plum::tr("el archivo no es un estado de PC Engine");
        case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
        case StateError::OtherGame: return cdMode() ? plum::tr("el estado es de otro disco") : plum::tr("el estado es de otra HuCard");
        default: return plum::tr("el estado está dañado");
    }
}

void PcEngine::saveBlocks(StateBlocks& blocks) {
    blocks.add("PECP", [&](plum::StateWriter& w) { cpu_.serialize(w); });
    blocks.add("PEVC", [&](plum::StateWriter& w) { vce_.serialize(w); });
    blocks.add("PEVD", [&](plum::StateWriter& w) { vdc_.serialize(w); });
    blocks.add("PEPS", [&](plum::StateWriter& w) { psg_.serialize(w); });
    blocks.add("PEMM", [&](plum::StateWriter& w) {
        w(ram_, sf2Bank_, lineClocks_, psgClocks_);
        pads_.serialize(w);
    });
    if (cdMode()) {
        blocks.add("PECD", [&](plum::StateWriter& w) {
            cd_.serialize(w);
            arcade_.serialize(w);
            w(cdRam_, superRam_);
        });
    }
}

bool PcEngine::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("PECP")) cpu_.serialize(r);
    else if (id == fourcc("PEVC")) vce_.serialize(r);
    else if (id == fourcc("PEVD")) vdc_.serialize(r);
    else if (id == fourcc("PEPS")) psg_.serialize(r);
    else if (id == fourcc("PEMM")) {
        r(ram_, sf2Bank_, lineClocks_, psgClocks_);
        pads_.serialize(r);
    } else if (id == fourcc("PECD") && cdMode()) {
        cd_.serialize(r);
        arcade_.serialize(r);
        r(cdRam_, superRam_);
        if (cdRam_.size() != 0x10000 || superRam_.size() != 0x30000) return false;
    }
    return r.ok();
}

bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error) {
    const size_t colon = code.find(':');
    auto hex = [](const std::string& s, uint32_t* v) {
        if (s.empty() || s.size() > 6) return false;
        uint32_t n = 0;
        for (char c : s) {
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return false;
            n = n << 4 | static_cast<uint32_t>(d);
        }
        *v = n;
        return true;
    };
    uint32_t address = 0, value = 0;
    if (colon == std::string::npos || !hex(code.substr(0, colon), &address) || !hex(code.substr(colon + 1), &value) ||
        value > 0xFF) {
        if (error) *error = plum::tr("un código de PC Engine es una dirección de la RAM y su byte: F8XXXX:YY");
        return false;
    }
    uint32_t offset = 0;
    // F8XXXX: bank and offset; 1FXXXX: the physical address, as libretro's lists write
    // it (banks F8-FB from 1F0000); XXXX: the logical one, with the RAM in page 1.
    if (colon == 6 && address >= 0xF80000 && address < 0xFC0000) offset = address & 0x1FFF;
    else if (colon == 6 && address >= 0x1F0000 && address < 0x1F8000) offset = address & 0x1FFF;
    else if (colon == 4 && address >= 0x2000 && address < 0x4000) offset = address & 0x1FFF;
    else {
        if (error) *error = plum::tr("la dirección no es de la RAM (F80000-F81FFF, 1F0000-1F1FFF o 2000-3FFF)");
        return false;
    }
    out->address = offset;
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plumpce
