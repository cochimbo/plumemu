// The WonderSwan's buses, ports, interrupts, timers, DMA and frames.
#include "wonderswan.h"

#include <cstddef>
#include <cstring>

#include "core/i18n.h"
#include "miniz.h"

namespace plumws {

namespace {

constexpr int kVisibleLines = Display::kHeight;
constexpr size_t kMaxRom = 16u << 20;

// The machine's own ports.
// What reads back from ports 00-B7 on the Color in colour mode: the low byte the bits
// that keep what was written, the high byte those that always read 1; FFFF, a port read
// some other way (FluBBa's WSHWTest, measured on the console).
constexpr uint16_t kPortBits[0xB8] = {
    0x003F, 0x00FF, 0xFFFF, 0x00FF, 0x003F, 0x007F, 0x00FF, 0x00FF,  // 00
    0x00FF, 0x00FF, 0x00FF, 0x00FF, 0x00FF, 0x00FF, 0x00FF, 0x00FF,  // 08
    0x00FF, 0x00FF, 0x00FF, 0x00FF, 0xFFFF, 0x003F, 0x00FF, 0x00FF,  // 10
    0xFFFF, 0x0000, 0xFFFF, 0x0000, 0x00FF, 0x00FF, 0x00FF, 0x00FF,  // 18
    0x0077, 0x0077, 0x0077, 0x0077, 0x0077, 0x0077, 0x0077, 0x0077,  // 20
    0x0070, 0x0077, 0x0070, 0x0077, 0x0070, 0x0077, 0x0070, 0x0077,  // 28
    0x0077, 0x0077, 0x0077, 0x0077, 0x0077, 0x0077, 0x0077, 0x0077,  // 30
    0x0070, 0x0077, 0x0070, 0x0077, 0x0070, 0x0077, 0x0070, 0x0077,  // 38
    0x00FE, 0x00FF, 0x000F, 0x0000, 0x00FE, 0x00FF, 0x00FE, 0x00FF,  // 40
    0x0040, 0x0000, 0x00FF, 0x00FF, 0x000F, 0x0000, 0x00FF, 0x00FF,  // 48
    0x000F, 0x0000, 0x005F, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,  // 50
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,  // 58
    0xFFFF, 0x0000, 0xFFFF, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,  // 60
    0x0000, 0x0000, 0x00FF, 0x006F, 0x0000, 0x0000, 0x0000, 0x0000,  // 68
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,  // 70
    0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,  // 78
    0x00FF, 0x0007, 0x00FF, 0x0007, 0x00FF, 0x0007, 0x00FF, 0x0007,  // 80
    0x00FF, 0x00FF, 0x00FF, 0x00FF, 0x00FF, 0x001F, 0x0017, 0x00FF,  // 88
    0x00EF, 0xFFFF, 0xFFFF, 0xFFFF, 0x000F, 0x00FF, 0xFFFF, 0xFFFF,  // 90
    0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0x0003, 0x0000,  // 98
    0xFFFF, 0x0000, 0x000F, 0x000F, 0x00FF, 0x00FF, 0x00FF, 0x00FF,  // A0
    0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0x0000, 0x0000, 0x0000,  // A8
    0xFFFF, 0xFFFF, 0x00FF, 0x00C4, 0xFFFF, 0xFFFF, 0x0000, 0x0010,  // B0
};

constexpr uint8_t kSystem = 0xA0, kTimerCtrl = 0xA2, kHReload = 0xA4, kVReload = 0xA6, kIntBase = 0xB0,
                  kSerialStatus = 0xB3, kIntEnable = 0xB2, kIntStatus = 0xB4, kKeypad = 0xB5, kIntAck = 0xB6,
                  kLinearBank = 0xC0, kSramBank = 0xC1, kRomBank0 = 0xC2, kRomBank1 = 0xC3;

}  // namespace

const WonderSwan::StateFormat WonderSwan::kStateFormat{0x53574C50 /* "PLWS" */, 1, 1u << 21, 1};

CartridgeInfo readCartridgeInfo(const std::vector<uint8_t>& rom) {
    CartridgeInfo c;
    if (rom.size() < 16) return c;
    const uint8_t* f = rom.data() + rom.size() - 10;
    c.publisher = f[0];
    c.color = (f[1] & 1) != 0;
    c.gameId = f[2];
    c.version = f[3];
    c.romSize = f[4];
    c.saveType = f[5];
    c.vertical = (f[6] & 1) != 0;
    c.rtc = f[7] != 0;
    c.checksum = static_cast<uint16_t>(f[8] | (f[9] << 8));
    switch (c.saveType) {
        case 0x01: c.sramBytes = 8 * 1024; break;
        case 0x02: c.sramBytes = 32 * 1024; break;
        case 0x03: c.sramBytes = 128 * 1024; break;
        case 0x04: c.sramBytes = 256 * 1024; break;
        case 0x05: c.sramBytes = 512 * 1024; break;
        case 0x10: c.eepromBytes = 128; break;
        case 0x20: c.eepromBytes = 2048; break;
        case 0x50: c.eepromBytes = 1024; break;
        default: break;
    }
    return c;
}

WonderSwan::WonderSwan() : frame_(std::make_unique<plum::VideoFrame>()) {
    setColor(true);
}

void WonderSwan::setColor(bool color) {
    color_ = color;
    cpu_.setSphinx(color);
    display_.setColor(color);
    internalEeprom_.setSize(color ? 2048 : 128);
}

bool WonderSwan::loadRom(std::vector<uint8_t> data, std::string* error) {
    if (data.size() < 0x100 || data.size() > kMaxRom) {
        if (error) *error = plum::tr("no es un cartucho de WonderSwan");
        return false;
    }
    // The cartridge sits at the top of the address space: an image of an odd size is padded
    // at its start, so that its last bytes (the reset jump and the header) stay last.
    size_t size = 1;
    while (size < data.size()) size <<= 1;
    if (size != data.size()) data.insert(data.begin(), size - data.size(), 0xFF);
    rom_ = std::move(data);
    romMask_ = static_cast<uint32_t>(rom_.size() - 1);
    romCrc_ = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, rom_.data(), rom_.size()));
    info_ = readCartridgeInfo(rom_);
    sram_.assign(info_.sramBytes, 0);
    cartEeprom_.setSize(info_.eepromBytes);
    setVertical(info_.vertical);
    powerCycle();
    return true;
}

void WonderSwan::setVertical(bool vertical) {
    vertical_ = vertical;
    if (vertical_ && !turned_) turned_ = std::make_unique<plum::VideoFrame>();
    if (vertical_) turnFrame();
}

void WonderSwan::turnFrame() {
    // A quarter to the left: the LCD's top right corner goes to the top left, its column
    // x to the row 223 - x, its line y to the column y.
    const plum::VideoFrame& f = *frame_;
    plum::VideoFrame& t = *turned_;
    const int w = Display::kWidth, h = Display::kHeight;
    t.width = h;
    t.height = w;
    t.wideLeft = t.wideRight = 0;
    t.interlaced = false;
    t.aspectLines = w;
    t.screenAspect = static_cast<float>(h) / w;
    t.oneBackground = f.oneBackground;
    t.frameNumber = f.frameNumber;
    constexpr int s = plum::VideoFrame::kMaxWidth;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int from = y * s + x, to = (w - 1 - x) * s + y;
            t.rgba[to] = f.rgba[from];
            t.info[to] = f.info[from];
            t.planeB[to] = f.planeB[from];
            t.planeA[to] = f.planeA[from];
            t.sprites[to] = f.sprites[from];
            t.planeBInfo[to] = f.planeBInfo[from];
            t.planeAInfo[to] = f.planeAInfo[from];
            t.spriteInfo[to] = f.spriteInfo[from];
        }
    // A line of the LCD is a column now: each row keeps the backdrop of the top line.
    for (int y = 0; y < w; ++y) {
        t.backdrop[y] = f.backdrop[0];
        t.lines[y] = plum::VideoFrame::Line{0, 0, f.lines[0].displayEnabled};
    }
}

std::vector<uint8_t> WonderSwan::saveData() const { return !sram_.empty() ? sram_ : cartEeprom_.data(); }

void WonderSwan::setSaveData(const std::vector<uint8_t>& data) {
    std::vector<uint8_t>& to = !sram_.empty() ? sram_ : cartEeprom_.data();
    for (size_t i = 0; i < to.size() && i < data.size(); ++i) to[i] = data[i];
    clearSaveChanged();
}

void WonderSwan::startUp() {
    // What the boot ROM leaves (it is not emulated): its lock set, the LCD on, a ramp of
    // shades, the stack at 0000:2000 and the cartridge's reset jump at FFFF:0000.
    V30MZ::State& s = cpu_.state();
    s.seg[V30MZ::SS] = 0;
    s.r[V30MZ::SP] = 0x2000;
    port_[kSystem] = static_cast<uint8_t>(0x85 | (color_ ? 0x02 : 0));
    port_[kLinearBank] = 0xFF;
    port_[kSramBank] = 0xFF;
    port_[kRomBank0] = 0xFF;
    port_[kRomBank1] = 0xFF;
    port_[kSerialStatus] = 0x04;
    display_.write(Display::ShadePool, 0x20);
    display_.write(Display::ShadePool + 1, 0x64);
    display_.write(Display::ShadePool + 2, 0xA8);
    display_.write(Display::ShadePool + 3, 0xFC);
}

void WonderSwan::reset() {
    cpu_.reset();
    display_.reset();
    sound_.reset();
    std::memset(port_, 0, sizeof port_);
    irqStatus_ = 0;
    hTimer_ = vTimer_ = 0;
    soundDmaCycles_ = 0;
    lastKeys_ = 0;
    lineCycles_ = 0;
    cpu_.setIrq(false);
    startUp();
    forgetLoadedThumbnail();
}

void WonderSwan::powerCycle() {
    std::memset(ram_, 0, sizeof ram_);
    reset();
}

uint8_t WonderSwan::read(uint32_t address) {
    address &= 0xFFFFF;
    if (address < 0x10000) {
        if (!color_ && address >= 0x4000) return 0x90;
        if (onRam) onRam(static_cast<uint16_t>(address), ram_[address], false);
        return ram_[address];
    }
    if (address < 0x20000) {
        if (sram_.empty()) return 0xFF;
        return sram_[((static_cast<uint32_t>(port_[kSramBank]) << 16) | (address & 0xFFFF)) % sram_.size()];
    }
    if (rom_.empty()) return 0xFF;
    if (address < 0x30000) return romRead((static_cast<uint32_t>(port_[kRomBank0]) << 16) | (address & 0xFFFF));
    if (address < 0x40000) return romRead((static_cast<uint32_t>(port_[kRomBank1]) << 16) | (address & 0xFFFF));
    return romRead((static_cast<uint32_t>(port_[kLinearBank] & 0x3F) << 20) | address);
}

void WonderSwan::write(uint32_t address, uint8_t value) {
    address &= 0xFFFFF;
    if (address < 0x10000) {
        if (!color_ && address >= 0x4000) return;
        ram_[address] = value;
        if (onRam) onRam(static_cast<uint16_t>(address), value, true);
    } else if (address < 0x20000 && !sram_.empty()) {
        sram_[((static_cast<uint32_t>(port_[kSramBank]) << 16) | (address & 0xFFFF)) % sram_.size()] = value;
        sramChanged_ = true;
    }
}

uint8_t WonderSwan::keys() const {
    const uint8_t select = port_[kKeypad] & 0x70;
    uint8_t v = 0;
    const plum::PadState& p = pad_;
    auto bits = [](bool a, bool b, bool c, bool d) { return static_cast<uint8_t>(static_cast<int>(a) | b << 1 | c << 2 | d << 3); };
    if (vertical_) {
        // The console turned a quarter to the left: its right side is up.
        if (select & 0x10) v |= bits(p.left, p.up, p.right, p.down);    // Y1-Y4
        if (select & 0x20) v |= bits(p.y, p.x, p.a, p.b);               // X1-X4
        if (select & 0x40) v |= bits(false, p.start, p.l, p.r);         // Start, A, B
    } else {
        if (select & 0x10) v |= bits(p.x, p.r, p.y, p.l);               // Y1-Y4
        if (select & 0x20) v |= bits(p.up, p.right, p.down, p.left);    // X1-X4
        if (select & 0x40) v |= bits(false, p.start, p.a, p.b);         // Start, A, B
    }
    return static_cast<uint8_t>(select | v);
}

void WonderSwan::setPads(const plum::PadState& one, const plum::PadState&) {
    pad_ = one;
    const uint8_t now = static_cast<uint8_t>(static_cast<int>(one.up) | one.right << 1 | one.down << 2 | one.left << 3 | one.x << 4 |
                                             one.y << 5 | one.start << 6 | (one.a || one.b || one.l || one.r) << 7);
    if (now & ~lastKeys_) raise(Key);
    lastKeys_ = now;
}

void WonderSwan::raise(uint8_t which) {
    if (port_[kIntEnable] & which) irqStatus_ |= which;
    updateIrq();
}

void WonderSwan::updateIrq() {
    const uint8_t pending = irqStatus_ & port_[kIntEnable];
    if (!pending) {
        cpu_.setIrq(false);
        return;
    }
    int n = 7;
    while (!(pending & (1 << n))) --n;
    cpu_.setIrq(true, static_cast<uint8_t>((port_[kIntBase] & 0xF8) + n));
}

uint8_t WonderSwan::in(uint16_t p16) {
    const uint8_t p = static_cast<uint8_t>(p16);
    const uint8_t v = port(p);
    if (p >= 0xB8) return v;
    uint16_t bits = kPortBits[p];
    if (!display_.colorMode()) {
        // In mono mode (and on the mono console) some display ports keep fewer bits, and
        // the Color's DMA ports read 0.
        if (p == 0x01) bits = 0x0007;
        else if (p == 0x04) bits = 0x001F;
        else if (p == 0x07) bits = 0x0077;
        else if (p >= 0x40 && p <= 0x52) bits = 0x0000;
        else if (p == 0x14 && !color_) bits = 0x00F1;
        // Ports the mono console does not have read the open bus: not modelled.
        if (!color_ && ((p >= 0x40 && p < 0x80) || p == 0x19 || p == 0x9E || p == 0x9F || p == 0xA1 || (p >= 0xAC && p <= 0xAF)))
            bits = 0xFFFF;
    }
    if (bits == 0xFFFF) return v;
    return static_cast<uint8_t>((v & bits) | (bits >> 8));
}

uint8_t WonderSwan::port(uint8_t p) {
    if (p < 0x40 || p == Display::DispMode) return display_.read(p);
    if (p >= 0x80 && p < 0xA0) return sound_.read(p);
    switch (p) {
        case kSystem: return static_cast<uint8_t>((port_[kSystem] & ~0x02) | (color_ ? 0x02 : 0));
        case 0xA8: return static_cast<uint8_t>(hTimer_);
        case 0xA9: return static_cast<uint8_t>(hTimer_ >> 8);
        case 0xAA: return static_cast<uint8_t>(vTimer_);
        case 0xAB: return static_cast<uint8_t>(vTimer_ >> 8);
        case kIntStatus: return irqStatus_;
        case kKeypad: return keys();
        case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: return internalEeprom_.read(p - 0xBA);
        case 0xC4: case 0xC5: case 0xC6: case 0xC7: case 0xC8: return cartEeprom_.read(p - 0xC4);
        case 0xCA: case 0xCB: return 0;  // no clock in the cartridge
        default: return port_[p];
    }
}

void WonderSwan::out(uint16_t p16, uint8_t v) {
    const uint8_t p = static_cast<uint8_t>(p16);
    if (p < 0x40 || p == Display::DispMode) {
        display_.write(p, v);
        return;
    }
    if (p >= 0x80 && p < 0xA0) {
        soundWrite(p, v);
        return;
    }
    switch (p) {
        case 0x48:
            port_[p] = v;
            if ((v & 0x80) && color_) generalDma();
            return;
        case 0x52:
            port_[p] = v;
            soundDmaCycles_ = 0;
            return;
        case kSystem: port_[p] = static_cast<uint8_t>((port_[p] & 0x81) | (v & 0x0D)); return;  // the lock stays on, 7 reads only
        case 0xA4: case 0xA5:
            port_[p] = v;
            hTimer_ = static_cast<uint16_t>(port_[0xA4] | (port_[0xA5] << 8));
            return;
        case 0xA6: case 0xA7:
            port_[p] = v;
            vTimer_ = static_cast<uint16_t>(port_[0xA6] | (port_[0xA7] << 8));
            return;
        case kIntEnable:
            port_[p] = v;
            irqStatus_ &= v;
            updateIrq();
            return;
        case kIntBase:
            port_[p] = v & 0xF8;  // the low bits are the interrupt's number
            updateIrq();
            return;
        case kIntAck:
            irqStatus_ &= static_cast<uint8_t>(~v);
            updateIrq();
            return;
        case kKeypad: port_[p] = v & 0x70; return;
        case 0xB1: return;  // serial out: what reads back is what came in (no link cable)
        case 0xBA: case 0xBB: case 0xBC: case 0xBD: case 0xBE: internalEeprom_.write(p - 0xBA, v); return;
        case 0xC4: case 0xC5: case 0xC6: case 0xC7: case 0xC8: cartEeprom_.write(p - 0xC4, v); return;
        default: port_[p] = v; return;
    }
}

void WonderSwan::generalDma() {
    // The Color's DMA: words from anywhere to RAM, the processor waiting meanwhile.
    uint32_t src = (port_[0x40] | (port_[0x41] << 8) | (port_[0x42] << 16)) & 0xFFFFE;
    uint16_t dst = static_cast<uint16_t>((port_[0x44] | (port_[0x45] << 8)) & 0xFFFE);
    uint16_t len = static_cast<uint16_t>((port_[0x46] | (port_[0x47] << 8)) & 0xFFFE);
    const int d = (port_[0x48] & 0x40) ? -2 : 2;
    lineCycles_ -= 5 + len;
    while (len) {
        ram_[dst] = read(src);
        ram_[static_cast<uint16_t>(dst + 1)] = read(src + 1);
        src = static_cast<uint32_t>(src + d) & 0xFFFFF;
        dst = static_cast<uint16_t>(dst + d);
        len = static_cast<uint16_t>(len - 2);
    }
    port_[0x40] = static_cast<uint8_t>(src);
    port_[0x41] = static_cast<uint8_t>(src >> 8);
    port_[0x42] = static_cast<uint8_t>(src >> 16);
    port_[0x44] = static_cast<uint8_t>(dst);
    port_[0x45] = static_cast<uint8_t>(dst >> 8);
    port_[0x46] = port_[0x47] = 0;
    port_[0x48] &= 0x7F;
}

void WonderSwan::soundDma(int cycles) {
    // The Color's sound DMA: bytes to channel 2's voice at 4, 6, 12 or 24 kHz.
    if (!color_ || !(port_[0x52] & 0x80)) return;
    static constexpr int kPeriods[4] = {768, 512, 256, 128};
    const int period = kPeriods[port_[0x52] & 3];
    soundDmaCycles_ += cycles;
    while (soundDmaCycles_ >= period && (port_[0x52] & 0x80)) {
        soundDmaCycles_ -= period;
        uint32_t src = (port_[0x4A] | (port_[0x4B] << 8) | (port_[0x4C] << 16)) & 0xFFFFF;
        uint32_t len = (port_[0x4E] | (port_[0x4F] << 8) | (port_[0x50] << 16)) & 0xFFFFF;
        soundWrite(0x89, read(src));
        src = (port_[0x52] & 0x40) ? src - 1 : src + 1;
        if (len) --len;
        if (!len) port_[0x52] &= 0x7F;
        port_[0x4A] = static_cast<uint8_t>(src);
        port_[0x4B] = static_cast<uint8_t>(src >> 8);
        port_[0x4C] = static_cast<uint8_t>((src >> 16) & 0x0F);
        port_[0x4E] = static_cast<uint8_t>(len);
        port_[0x4F] = static_cast<uint8_t>(len >> 8);
        port_[0x50] = static_cast<uint8_t>((len >> 16) & 0x0F);
    }
}

void WonderSwan::runFrame() {
    if (!loaded()) return;
    const int lines = display_.linesPerFrame();
    for (int line = 0; line < lines; ++line) {
        display_.setLine(line);
        if (line == display_.read(Display::LineCmp)) raise(LineMatch);
        if (line == kVisibleLines) {
            display_.latchSprites();
            raise(VBlank);
            // A counter at 1 raises its interrupt even with the timer off (FluBBa's
            // WSHWTest); it only counts down when on.
            if (vTimer_ == 1) raise(VBlankTimer);
            if ((port_[kTimerCtrl] & 0x04) && vTimer_ && --vTimer_ == 0 && (port_[kTimerCtrl] & 0x08))
                vTimer_ = static_cast<uint16_t>(port_[0xA6] | (port_[0xA7] << 8));
        }
        lineCycles_ += kLineCycles;
        while (lineCycles_ > 0) lineCycles_ -= cpu_.step();
        if (line < kVisibleLines && drawing_) display_.renderLine(line, *frame_);
        if (hTimer_ == 1) raise(HBlankTimer);
        if ((port_[kTimerCtrl] & 0x01) && hTimer_ && --hTimer_ == 0 && (port_[kTimerCtrl] & 0x02))
            hTimer_ = static_cast<uint16_t>(port_[0xA4] | (port_[0xA5] << 8));
        sound_.run(kLineCycles);
        soundDma(kLineCycles);
    }
    for (const plum::CheatPatch& c : cheats_)
        if (c.address < kRamSize && (c.compare < 0 || ram_[c.address] == c.compare)) ram_[c.address] = static_cast<uint8_t>(c.value);
    frame_->frameNumber = frames_;
    if (vertical_ && drawing_) turnFrame();
    ++frames_;
}

uint32_t WonderSwan::checksum() {
    return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_, color_ ? kRamSize : 0x4000));
}

uint32_t WonderSwan::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    // The RAM, then the cartridge's save RAM.
    uint32_t n = 0;
    for (; n < count; ++n) {
        const uint32_t a = address + n;
        if (a < kRamSize) buffer[n] = ram_[a];
        else if (a - kRamSize < sram_.size()) buffer[n] = sram_[a - kRamSize];
        else break;
    }
    return n;
}

std::string WonderSwan::stateError(StateError e) const {
    switch (e) {
        case StateError::NotAState: return plum::tr("el archivo no es un estado de WonderSwan");
        case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
        case StateError::OtherGame: return plum::tr("el estado es de otro cartucho");
        default: return plum::tr("el estado está dañado");
    }
}

void WonderSwan::saveStateHeader(plum::StateWriter& w) {
    uint8_t color = color_ ? 1 : 0;
    w(color);
}

std::string WonderSwan::checkStateHeader(const uint8_t* header) const {
    if ((header[0] != 0) == color_) return {};
    return color_ ? plum::tr("el estado es de una WonderSwan, no de una WonderSwan Color")
                  : plum::tr("el estado es de una WonderSwan Color, no de una WonderSwan");
}

void WonderSwan::saveBlocks(StateBlocks& blocks) {
    blocks.add("WSCP", [&](plum::StateWriter& w) { cpu_.serialize(w); });
    blocks.add("WSDP", [&](plum::StateWriter& w) { display_.serialize(w); });
    blocks.add("WSSN", [&](plum::StateWriter& w) { sound_.serialize(w); });
    blocks.add("WSMM", [&](plum::StateWriter& w) {
        w(ram_, port_, irqStatus_, hTimer_, vTimer_, soundDmaCycles_, lastKeys_, lineCycles_, sram_);
        internalEeprom_.serialize(w);
        cartEeprom_.serialize(w);
    });
}

bool WonderSwan::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("WSCP")) cpu_.serialize(r);
    else if (id == fourcc("WSDP")) display_.serialize(r);
    else if (id == fourcc("WSSN")) sound_.serialize(r);
    else if (id == fourcc("WSMM")) {
        r(ram_, port_, irqStatus_, hTimer_, vTimer_, soundDmaCycles_, lastKeys_, lineCycles_, sram_);
        internalEeprom_.serialize(r);
        cartEeprom_.serialize(r);
        updateIrq();
    }
    return r.ok();
}

bool decodeCheat(const std::string& code, plum::CheatPatch* out, std::string* error) {
    const size_t colon = code.find(':');
    auto hex = [](const std::string& s, uint32_t* v) {
        if (s.empty() || s.size() > 7) return false;  // libretro's lists write 001E24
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
        if (error) *error = plum::tr("un código de WonderSwan es una dirección de la RAM y su byte: XXXX:YY");
        return false;
    }
    if (address >= WonderSwan::kRamSize) {
        if (error) *error = plum::tr("la dirección no es de la RAM (0000-FFFF)");
        return false;
    }
    out->address = address;
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plumws
