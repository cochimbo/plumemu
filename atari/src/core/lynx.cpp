// The Lynx's bus, Mikey, Suzy, the cartridge, the frames and the sound.
#include "lynx.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "core/i18n.h"
#include "miniz.h"

namespace plumatari {

namespace {

// Suzy's address registers, as offsets from FC00.
constexpr int kTmpAdr = 0x00, kTiltAcum = 0x02, kHOff = 0x04, kVOff = 0x06, kVidBas = 0x08, kCollBas = 0x0A, kScbNext = 0x10,
              kSprDLine = 0x12, kHPosStrt = 0x14, kVPosStrt = 0x16, kSprHSiz = 0x18, kSprVSiz = 0x1A, kStretch = 0x1C,
              kTilt = 0x1E, kCollOff = 0x24, kHSizOff = 0x28, kVSizOff = 0x2A, kScbAdr = 0x2C;
// The maths' registers by their letters, A-P, at their addresses.
constexpr int A = 0, B = 1, C = 2, D = 3, E = 4, F = 5, G = 6, H = 7, J = 9, K = 10, L = 11, M = 12, N = 13, P = 15;
int mathIndex(uint8_t r) {
    switch (r) {
        case 0x52: return D;
        case 0x53: return C;
        case 0x54: return B;
        case 0x55: return A;
        case 0x56: return P;
        case 0x57: return N;
        case 0x60: return H;
        case 0x61: return G;
        case 0x62: return F;
        case 0x63: return E;
        case 0x6C: return M;
        case 0x6D: return L;
        case 0x6E: return K;
        case 0x6F: return J;
        default: return -1;
    }
}
// The counters each one's underflow clocks, when that one counts linked (clock 7): timers
// 0, 2, 4 in a row, and 1, 3, 5, 7, the four sound channels and back to 1.
constexpr int kNext[12] = {2, 3, 4, 5, -1, 7, -1, 8, 9, 10, 11, 1};
constexpr int kCpuTicks = 5;  // a processor cycle, in the system's ticks (4 and a wait)

}  // namespace

const Lynx::StateFormat Lynx::kStateFormat{0x584C4C50 /* "PLLX" */, 1, 1u << 20, 0};

Lynx::Lynx() : frame_(std::make_unique<plum::VideoFrame>()), turned_(std::make_unique<plum::VideoFrame>()) {}

bool Lynx::setBios(const std::vector<uint8_t>& rom) {
    if (rom.size() != kBiosSize) return false;
    std::copy(rom.begin(), rom.end(), bios_.begin());
    hasBios_ = true;
    return true;
}

bool Lynx::loadRom(std::vector<uint8_t> data, std::string* error) {
    const uint32_t crc = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
    title_.clear();
    rotation_ = 0;
    bll_ = false;
    program_.clear();
    cart_.clear();
    if (data.size() > 10 && std::memcmp(&data[6], "BS93", 4) == 0) {
        // A BLL program: where it goes and how long it is, big-endian, then itself.
        programAt_ = static_cast<uint16_t>(data[2] << 8 | data[3]);
        const size_t length = std::min<size_t>(data.size() - 10, 0x10000u - programAt_);
        program_.assign(data.begin() + 10, data.begin() + 10 + static_cast<ptrdiff_t>(length));
        bll_ = true;
    } else {
        if (data.size() > 64 && std::memcmp(data.data(), "LYNX", 4) == 0) {
            pageSize_[0] = data[4] | data[5] << 8;
            pageSize_[1] = data[6] | data[7] << 8;
            for (int i = 10; i < 42 && data[static_cast<size_t>(i)]; ++i) title_ += static_cast<char>(data[static_cast<size_t>(i)]);
            rotation_ = data[58] <= 2 ? data[58] : 0;
            data.erase(data.begin(), data.begin() + 64);
        } else {
            pageSize_[0] = static_cast<uint32_t>(data.size() / 256);
            pageSize_[1] = 0;
        }
        const bool sizes = pageSize_[0] == 256 || pageSize_[0] == 512 || pageSize_[0] == 1024 || pageSize_[0] == 2048;
        if (!sizes || data.size() < 256u * pageSize_[0]) {
            if (error) *error = plum::tr("no es un cartucho de Lynx");
            return false;
        }
        if (!hasBios_) {
            if (error) *error = plum::tr("falta la BIOS de la Lynx (lynxboot.img): elígela en Consola > BIOS");
            return false;
        }
        cart_ = std::move(data);
        bank1At_ = 256u * pageSize_[0];
        if (cart_.size() < bank1At_ + 256u * pageSize_[1]) pageSize_[1] = 0;
    }
    romCrc_ = crc;
    loaded_ = true;
    setRotation(rotation_);
    powerCycle();
    return true;
}

void Lynx::setRotation(int r) { rotation_ = r >= 0 && r <= 2 ? r : 0; }

double Lynx::refreshRate() const {
    // A line is timer 0's period, a frame timer 2's lines.
    const Counter& t0 = counters_[0];
    const Counter& t2 = counters_[2];
    const double lineUs = (t0.backup + 1.0) * (1 << (t0.ctla & 7));
    const double hz = 1e6 / (lineUs * (t2.backup + 1.0));
    return (t0.ctla & 7) == 7 || hz < 40 || hz > 90 ? 75.0 : hz;
}

void Lynx::reset() {
    for (Counter& c : counters_) c = Counter{};
    for (Channel& c : channels_) c = Channel{};
    pending_ = dispctl_ = pbkup_ = iodir_ = iodat_ = sysctl1_ = serctl_ = mstereo_ = 0;
    dispadr_ = lineAdr_ = 0;
    std::memset(green_, 0, sizeof green_);
    std::memset(bluered_, 0, sizeof bluered_);
    lineCount_ = lastLines_ = 0;
    us_ = 0;
    subTick_ = 0;
    sleeping_ = frameDone_ = false;
    std::memset(suzy_, 0, sizeof suzy_);
    sreg(kHSizOff) = sreg(kVSizOff) = 0x007F;
    std::memset(math_, 0, sizeof math_);
    mathOverflow_ = lastCarry_ = false;
    sprctl0_ = sprctl1_ = sprcoll_ = sprsys_ = sprgo_ = suzyBusEn_ = 0;
    for (int i = 0; i < 16; ++i) pens_[i] = static_cast<uint8_t>(i);
    shifter_ = 0;
    counter_ = 0;
    strobe_ = addrData_ = false;
    mapctl_ = 0;
    samplePhase_ = accL_ = accR_ = 0;
    accN_ = 0;
    cpu_.state() = C65SC02::State{};
    if (bll_) {
        // As a BLL loader leaves it: the program in RAM, run from its start.
        std::copy(program_.begin(), program_.end(), ram_.begin() + programAt_);
        mapctl_ = 0x08;  // the vectors are RAM's
        cpu_.state().pc = programAt_;
    } else {
        cpu_.reset();
    }
    updateIrq();
    forgetLoadedThumbnail();
}

void Lynx::powerCycle() {
    ram_.fill(0);
    reset();
}

// ---- The bus.

uint8_t Lynx::read(uint16_t a) {
    if (a >= 0xFC00) {
        if (a == 0xFFF9) return mapctl_;
        if (a < 0xFD00) {
            if (!(mapctl_ & 0x01)) return suzyRead(static_cast<uint8_t>(a));
        } else if (a < 0xFE00) {
            if (!(mapctl_ & 0x02)) return mikeyRead(static_cast<uint8_t>(a));
        } else if (a < 0xFFF8) {
            if (!(mapctl_ & 0x04) && hasBios_) return bios_[a - 0xFE00];
        } else if (a >= 0xFFFA) {
            if (!(mapctl_ & 0x08) && hasBios_) return bios_[a - 0xFE00];
        }
    }
    if (onRam) onRam(a, ram_[a], false);
    return ram_[a];
}

void Lynx::write(uint16_t a, uint8_t v) {
    if (a >= 0xFC00) {
        if (a == 0xFFF9) {
            mapctl_ = v;
            return;
        }
        if (a < 0xFD00 && !(mapctl_ & 0x01)) return suzyWrite(static_cast<uint8_t>(a), v);
        if (a >= 0xFD00 && a < 0xFE00 && !(mapctl_ & 0x02)) {
            const uint8_t r = static_cast<uint8_t>(a);
            mikeyWrite(r, v);
            if (onSoundWrite && r >= 0x20 && r <= 0x50) onSoundWrite(r, v, ticks_);
            return;
        }
    }
    if (onRam) onRam(a, v, true);
    ram_[a] = v;
}

// ---- The cartridge: an 8-bit page number shifted in on the strobe's rising edges, and a
// counter in the page that each read moves on.

uint8_t Lynx::cartRead(int bank) {
    const uint32_t size = pageSize_[bank];
    if (!size || cart_.empty()) return 0xFF;
    const size_t at = (bank ? bank1At_ : 0) + static_cast<size_t>(shifter_) * size + (counter_ % size);
    const uint8_t v = at < cart_.size() ? cart_[at] : 0xFF;
    if (!strobe_) counter_ = (counter_ + 1) % size;
    return v;
}

// ---- Mikey.

uint8_t Lynx::mikeyRead(uint8_t r) {
    if (r < 0x20) {
        const Counter& t = counters_[r >> 2];
        switch (r & 3) {
            case 0: return t.backup;
            case 1: return t.ctla;
            case 2: return t.count;
            default: return t.ctlb;
        }
    }
    if (r < 0x40) {
        const int ch = (r - 0x20) >> 3;
        const Counter& t = counters_[8 + ch];
        const Channel& c = channels_[ch];
        switch (r & 7) {
            case 0: return static_cast<uint8_t>(c.volume);
            case 1: return c.feedback;
            case 2: return static_cast<uint8_t>(c.output);
            case 3: return static_cast<uint8_t>(c.shift);
            case 4: return t.backup;
            case 5: return t.ctla;
            case 6: return t.count;
            default: return static_cast<uint8_t>((c.shift >> 4 & 0xF0) | (t.ctlb & 0x0F));
        }
    }
    switch (r) {
        case 0x50: return mstereo_;
        case 0x80: case 0x81: return pending_;
        case 0x88: return 0x01;  // MIKEYHREV
        case 0x8A: return iodir_;
        case 0x8B: return static_cast<uint8_t>((iodat_ & iodir_) | (~iodir_ & 0x04));  // no expansion
        case 0x8C: return 0xA0;  // SERCTL: the transmitter ready and empty, nothing received
        case 0x92: return dispctl_;
        case 0x93: return pbkup_;
        case 0x94: return static_cast<uint8_t>(dispadr_);
        case 0x95: return static_cast<uint8_t>(dispadr_ >> 8);
        default: break;
    }
    if (r >= 0xA0 && r < 0xB0) return green_[r - 0xA0];
    if (r >= 0xB0 && r < 0xC0) return bluered_[r - 0xB0];
    return 0xFF;
}

void Lynx::mikeyWrite(uint8_t r, uint8_t v) {
    if (r < 0x20) {
        Counter& t = counters_[r >> 2];
        switch (r & 3) {
            case 0: t.backup = v; break;
            case 1:
                t.ctla = v;
                if (v & 0x40) t.ctlb &= static_cast<uint8_t>(~0x08);  // reset its done
                if (!(v & 0x80)) {  // its interrupt off: one it had pending goes
                    pending_ &= static_cast<uint8_t>(~(1 << (r >> 2)));
                    updateIrq();
                }
                break;
            case 2: t.count = v; break;
            default: t.ctlb = v; break;
        }
        return;
    }
    if (r < 0x40) {
        const int ch = (r - 0x20) >> 3;
        Counter& t = counters_[8 + ch];
        Channel& c = channels_[ch];
        switch (r & 7) {
            case 0: c.volume = static_cast<int8_t>(v); break;
            case 1: c.feedback = v; break;
            case 2: c.output = static_cast<int8_t>(v); break;
            case 3: c.shift = static_cast<uint16_t>((c.shift & 0xF00) | v); break;
            case 4: t.backup = v; break;
            case 5:
                t.ctla = v;
                if (v & 0x40) t.ctlb &= static_cast<uint8_t>(~0x08);
                break;
            case 6: t.count = v; break;
            default:
                c.shift = static_cast<uint16_t>((c.shift & 0x0FF) | (v & 0xF0) << 4);
                t.ctlb = static_cast<uint8_t>(v & 0x0F);
                break;
        }
        return;
    }
    switch (r) {
        case 0x50: mstereo_ = v; break;
        case 0x80: pending_ &= static_cast<uint8_t>(~v); updateIrq(); break;  // INTRST
        case 0x81: pending_ |= v; updateIrq(); break;                           // INTSET
        case 0x87: {  // SYSCTL1: the cartridge's address strobe
            const bool strobe = v & 0x01;
            if (strobe) counter_ = 0;
            if (strobe && !strobe_) shifter_ = static_cast<uint8_t>(shifter_ << 1 | (addrData_ ? 1 : 0));
            strobe_ = strobe;
            sysctl1_ = v;
            break;
        }
        case 0x8A: iodir_ = v; break;
        case 0x8B:
            iodat_ = v;
            addrData_ = v & 0x02;  // the cartridge's address data
            break;
        case 0x8C: serctl_ = v; break;
        case 0x91: {  // CPUSLEEP: Suzy draws, if told to; the processor waits
            if (sprgo_ & 0x01) {
                const int cost = paintSprites();
                sprgo_ &= static_cast<uint8_t>(~0x01);
                advance(cost);
            } else {
                sleeping_ = true;
            }
            break;
        }
        case 0x92: dispctl_ = v; break;
        case 0x93: pbkup_ = v; break;
        case 0x94: dispadr_ = static_cast<uint16_t>((dispadr_ & 0xFF00) | (v & 0xFC)); break;
        case 0x95: dispadr_ = static_cast<uint16_t>((dispadr_ & 0x00FF) | v << 8); break;
        default:
            if (r >= 0xA0 && r < 0xB0) green_[r - 0xA0] = v;
            else if (r >= 0xB0 && r < 0xC0) bluered_[r - 0xB0] = v;
            break;
    }
}

// ---- Time.

void Lynx::advance(int ticks) {
    ticks_ += static_cast<uint64_t>(ticks);
    subTick_ += ticks;
    while (subTick_ >= 16) {
        subTick_ -= 16;
        microsecond();
    }
}

void Lynx::microsecond() {
    ++us_;
    for (int i = 0; i < 12; ++i) {
        const int sel = counters_[i].ctla & 7;
        if (sel != 7 && (us_ & ((1u << sel) - 1)) == 0) clockCounter(i, 0);
    }
    // The sound: the channels' outputs, left and right (MSTEREO's bits turn a side off).
    int left = 0, right = 0;
    for (int ch = 0; ch < 4; ++ch) {
        if (!(mstereo_ & (0x10 << ch))) left += channels_[ch].output;
        if (!(mstereo_ & (0x01 << ch))) right += channels_[ch].output;
    }
    accL_ += left;
    accR_ += right;
    ++accN_;
    samplePhase_ += sampleRate_ / 1e6;
    if (samplePhase_ >= 1.0) {
        samplePhase_ -= 1.0;
        const double scale = 60.0;
        samples_.push_back(static_cast<int16_t>(std::clamp(accL_ / accN_ * scale, -32768.0, 32767.0)));
        samples_.push_back(static_cast<int16_t>(std::clamp(accR_ / accN_ * scale, -32768.0, 32767.0)));
        accL_ = accR_ = 0;
        accN_ = 0;
    }
}

void Lynx::clockCounter(int i, int depth) {
    Counter& t = counters_[i];
    if (!(t.ctla & 0x08)) return;                         // not counting
    if ((t.ctlb & 0x08) && !(t.ctla & 0x10)) return;      // done, and no reload
    if (t.count == 0) underflow(i, depth);
    else --t.count;
}

void Lynx::underflow(int i, int depth) {
    Counter& t = counters_[i];
    t.ctlb |= 0x08;  // done
    if (t.ctla & 0x10) t.count = t.backup;
    if (i < 8) {
        if (t.ctla & 0x80) {
            pending_ |= static_cast<uint8_t>(1 << i);
            updateIrq();
            sleeping_ = false;
        }
        if (i == 0) line();
        else if (i == 2) endFrame();
    } else {
        // A sound channel: its shift register moves on, the new bit its taps' inverted parity.
        Channel& c = channels_[i - 8];
        const uint16_t taps = static_cast<uint16_t>((c.feedback & 0x3F) | (c.feedback & 0xC0) << 4 | (t.ctla & 0x80));
        int parity = 0;
        for (uint16_t s = static_cast<uint16_t>(c.shift & taps); s; s &= static_cast<uint16_t>(s - 1)) parity ^= 1;
        const int bit = parity ^ 1;
        c.shift = static_cast<uint16_t>(((c.shift << 1) | bit) & 0xFFF);
        if (t.ctla & 0x20) {  // integrating
            const int out = c.output + (bit ? c.volume : -c.volume);
            c.output = static_cast<int8_t>(std::clamp(out, -128, 127));
        } else {
            c.output = static_cast<int8_t>(bit ? c.volume : -c.volume);
        }
    }
    const int next = kNext[i];
    if (next >= 0 && depth < 12 && (counters_[next].ctla & 7) == 7) clockCounter(next, depth + 1);
}

// Timer 0's underflow: a line. The lines after the frame's blank ones show the screen's
// rows, 80 bytes each from DISPADR.
void Lynx::line() {
    const int blank = std::max(0, counters_[2].backup + 1 - kHeight);
    const int row = lineCount_ - blank;
    ++lineCount_;
    if (row < 0 || row >= kHeight || !drawing_) return;
    plum::VideoFrame& f = *frame_;
    const bool on = dispctl_ & 0x01, flip = dispctl_ & 0x02;
    using plum::Layer;
    using plum::Pixel;
    for (int x = 0; x < kWidth; ++x) {
        uint8_t pen = 0;
        if (on) {
            // Flipped, the buffer is read from its end backwards.
            const int bx = flip ? kWidth - 1 - x : x;
            const uint16_t at = flip ? static_cast<uint16_t>(lineAdr_ - row * 80 - bx / 2) : static_cast<uint16_t>(lineAdr_ + row * 80 + bx / 2);
            const uint8_t b = ram_[at];
            pen = (bx & 1) == flip ? b >> 4 : b & 0x0F;
        }
        const uint8_t r = bluered_[pen] & 0x0F, g = green_[pen] & 0x0F, bl = bluered_[pen] >> 4;
        const uint32_t rgb = 0xFF000000u | static_cast<uint32_t>(r * 17) << 16 | static_cast<uint32_t>(g * 17) << 8 | bl * 17u;
        const size_t i = static_cast<size_t>(row) * plum::VideoFrame::kMaxWidth + static_cast<size_t>(x);
        // Pen 0 is the background most games clear to; the rest is drawn by sprites.
        const Layer layer = pen ? Layer::Sprite : Layer::Backdrop;
        const Pixel info{pen, layer, false, plum::Shade::Normal, pen};
        f.rgba[i] = rgb;
        f.info[i] = info;
        f.planeB[i] = 0;
        f.planeBInfo[i] = Pixel{};
        f.planeA[i] = 0;
        f.planeAInfo[i] = Pixel{};
        f.sprites[i] = pen ? rgb : 0;
        f.spriteInfo[i] = pen ? info : Pixel{};
    }
    f.backdrop[static_cast<size_t>(row)] = 0xFF000000u | static_cast<uint32_t>((bluered_[0] & 0x0F) * 17) << 16 |
                                           static_cast<uint32_t>((green_[0] & 0x0F) * 17) << 8 | (bluered_[0] >> 4) * 17u;
    f.lines[static_cast<size_t>(row)] = plum::VideoFrame::Line{0, 0, on};
}

// Timer 2's underflow: the frame's end; the next one shows DISPADR's buffer.
void Lynx::endFrame() {
    lastLines_ = lineCount_;
    lineCount_ = 0;
    lineAdr_ = dispadr_;
    frameDone_ = true;
}

void Lynx::runFrame() {
    if (!loaded_) return;
    frameDone_ = false;
    // To the frame's end, or a sixtieth of a second's worth of ticks while the timers are
    // not set up yet.
    long ticks = 0;
    const long limit = static_cast<long>(kClockHz / 30);
    while (!frameDone_ && ticks < limit) {
        int t;
        if (sleeping_) {
            t = 16;
            if (pending_) sleeping_ = false;
        } else {
            t = cpu_.step() * kCpuTicks;
        }
        advance(t);
        ticks += t;
    }
    plum::VideoFrame& f = *frame_;
    f.width = kWidth;
    f.height = kHeight;
    f.aspectLines = kHeight;
    f.screenAspect = static_cast<float>(kWidth) / kHeight;
    f.oneBackground = true;
    f.interlaced = false;
    f.wideLeft = f.wideRight = 0;
    f.frameNumber = frames_;
    if (rotation_ && drawing_) turnFrame();
    for (const plum::CheatPatch& c : cheats_)
        if (c.address < 0x10000 && (c.compare < 0 || ram_[c.address] == c.compare)) ram_[c.address] = static_cast<uint8_t>(c.value);
    ++frames_;
}

// A game held turned: the picture turned with it, a quarter left or right.
void Lynx::turnFrame() {
    const plum::VideoFrame& f = *frame_;
    plum::VideoFrame& t = *turned_;
    const int w = kWidth, h = kHeight;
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
            // Left: the screen's column x to the row w-1-x, its row y to the column y. Right:
            // the column x to the row x, the row y to the column h-1-y.
            const int from = y * s + x;
            const int to = rotation_ == 1 ? (w - 1 - x) * s + y : x * s + (h - 1 - y);
            t.rgba[to] = f.rgba[from];
            t.info[to] = f.info[from];
            t.planeB[to] = f.planeB[from];
            t.planeA[to] = f.planeA[from];
            t.sprites[to] = f.sprites[from];
            t.planeBInfo[to] = f.planeBInfo[from];
            t.planeAInfo[to] = f.planeAInfo[from];
            t.spriteInfo[to] = f.spriteInfo[from];
        }
    for (int y = 0; y < w; ++y) {
        t.backdrop[static_cast<size_t>(y)] = f.backdrop[0];
        t.lines[static_cast<size_t>(y)] = plum::VideoFrame::Line{0, 0, f.lines[0].displayEnabled};
    }
}

// ---- Suzy.

uint8_t Lynx::joypad() const {
    const plum::PadState& p = pad_;
    bool up = p.up, down = p.down, left = p.left, right = p.right;
    // Held turned, the cross turns with the picture.
    if (rotation_ == 1) up = p.left, right = p.up, down = p.right, left = p.down;
    else if (rotation_ == 2) up = p.right, right = p.down, down = p.left, left = p.up;
    if (sprsys_ & 0x08) std::swap(up, down), std::swap(left, right);  // left-handed
    return static_cast<uint8_t>(up << 7 | down << 6 | left << 5 | right << 4 | p.l << 3 | p.r << 2 | p.b << 1 | (p.a ? 1 : 0));
}

void Lynx::setPads(const plum::PadState& one, const plum::PadState&) { pad_ = one; }

uint8_t Lynx::suzyRead(uint8_t r) {
    if (r < 0x30) return static_cast<uint8_t>(r & 1 ? suzy_[r >> 1] >> 8 : suzy_[r >> 1]);
    if (const int m = mathIndex(r); m >= 0) return math_[m];
    switch (r) {
        case 0x80: return sprctl0_;
        case 0x81: return sprctl1_;
        case 0x82: return sprcoll_;
        case 0x88: return 0x01;  // SUZYHREV
        case 0x90: return suzyBusEn_;
        case 0x91: return sprgo_;
        case 0x92:  // SPRSYS: the maths done, its overflow and carry, the settings, Suzy idle
            return static_cast<uint8_t>((mathOverflow_ ? 0x40 : 0) | (lastCarry_ ? 0x20 : 0) | (sprsys_ & 0x18));
        case 0xB0: return joypad();
        case 0xB1: return pad_.start ? 0x01 : 0x00;  // SWITCHES: Pause
        case 0xB2: return cartRead(0);
        case 0xB3: return cartRead(1);
        default: return 0xFF;
    }
}

void Lynx::suzyWrite(uint8_t r, uint8_t v) {
    if (r < 0x30) {
        uint16_t& reg = suzy_[r >> 1];
        // The low byte written clears the high one.
        reg = r & 1 ? static_cast<uint16_t>((reg & 0x00FF) | v << 8) : v;
        return;
    }
    if (const int m = mathIndex(r); m >= 0) {
        math_[m] = v;
        switch (m) {
            case D: math_[C] = 0; break;
            case B: math_[A] = 0; break;
            case A: multiply(); break;
            case P: math_[N] = 0; break;
            case E: divide(); break;
            case M: math_[L] = 0, mathOverflow_ = false; break;
            case K: math_[J] = 0; break;
            default: break;
        }
        return;
    }
    switch (r) {
        case 0x80: sprctl0_ = v; break;
        case 0x81: sprctl1_ = v; break;
        case 0x82: sprcoll_ = v; break;
        case 0x90: suzyBusEn_ = v; break;
        case 0x91: sprgo_ = v; break;
        case 0x92: sprsys_ = v; break;
        default: break;
    }
}

// AB times CD into EFGH (signed if SPRSYS says so), added to JKLM if it says that.
void Lynx::multiply() {
    uint32_t ab = static_cast<uint32_t>(math_[A] << 8 | math_[B]), cd = static_cast<uint32_t>(math_[C] << 8 | math_[D]);
    bool negative = false;
    if (sprsys_ & 0x80) {
        if (ab & 0x8000) ab = (~ab + 1) & 0xFFFF, negative = !negative;
        if (cd & 0x8000) cd = (~cd + 1) & 0xFFFF, negative = !negative;
    }
    uint32_t product = ab * cd;
    if (negative) product = ~product + 1;
    math_[E] = static_cast<uint8_t>(product >> 24);
    math_[F] = static_cast<uint8_t>(product >> 16);
    math_[G] = static_cast<uint8_t>(product >> 8);
    math_[H] = static_cast<uint8_t>(product);
    if (sprsys_ & 0x40) {
        const uint32_t acc = static_cast<uint32_t>(math_[J] << 24 | math_[K] << 16 | math_[L] << 8 | math_[M]);
        const uint64_t sum = static_cast<uint64_t>(acc) + product;
        lastCarry_ = sum >> 32;
        if (lastCarry_) mathOverflow_ = true;
        math_[J] = static_cast<uint8_t>(sum >> 24);
        math_[K] = static_cast<uint8_t>(sum >> 16);
        math_[L] = static_cast<uint8_t>(sum >> 8);
        math_[M] = static_cast<uint8_t>(sum);
    }
}

// EFGH over NP: the quotient in ABCD, the remainder in JKLM.
void Lynx::divide() {
    const uint32_t efgh = static_cast<uint32_t>(math_[E] << 24 | math_[F] << 16 | math_[G] << 8 | math_[H]);
    const uint32_t np = static_cast<uint32_t>(math_[N] << 8 | math_[P]);
    uint32_t q = 0xFFFFFFFF, rem = 0;
    if (np) q = efgh / np, rem = efgh % np;
    mathOverflow_ = np == 0;
    math_[A] = static_cast<uint8_t>(q >> 24);
    math_[B] = static_cast<uint8_t>(q >> 16);
    math_[C] = static_cast<uint8_t>(q >> 8);
    math_[D] = static_cast<uint8_t>(q);
    math_[J] = static_cast<uint8_t>(rem >> 24);
    math_[K] = static_cast<uint8_t>(rem >> 16);
    math_[L] = static_cast<uint8_t>(rem >> 8);
    math_[M] = static_cast<uint8_t>(rem);
}

// The chain of sprite control blocks from SCBNEXT, each drawn into VIDBAS's buffer; what
// it took, in ticks.
int Lynx::paintSprites() {
    int cost = 0;
    uint16_t scb = sreg(kScbNext);
    for (int guard = 0; guard < 4096 && (scb >> 8); ++guard) {
        sreg(kScbAdr) = scb;
        sprctl0_ = ram_[scb];
        sprctl1_ = ram_[static_cast<uint16_t>(scb + 1)];
        sprcoll_ = ram_[static_cast<uint16_t>(scb + 2)];
        const uint16_t next = peek16(static_cast<uint16_t>(scb + 3));
        cost += 5 * 4;
        if (!(sprctl1_ & 0x04)) drawSprite(scb, cost);  // not skipped
        sreg(kScbNext) = next;
        scb = next;
    }
    return cost + 64;
}

void Lynx::drawSprite(uint16_t scb, int& cost) {
    uint16_t at = static_cast<uint16_t>(scb + 5);
    auto next16 = [&] {
        const uint16_t v = peek16(at);
        at = static_cast<uint16_t>(at + 2);
        cost += 8;
        return v;
    };
    sreg(kSprDLine) = next16();
    sreg(kHPosStrt) = next16();
    sreg(kVPosStrt) = next16();
    const int reload = (sprctl1_ >> 4) & 3;
    if (reload >= 1) sreg(kSprHSiz) = next16(), sreg(kSprVSiz) = next16();
    if (reload >= 2) sreg(kStretch) = next16();
    if (reload >= 3) sreg(kTilt) = next16();
    if (!(sprctl1_ & 0x08)) {  // a new palette: 16 pens, two to a byte
        for (int i = 0; i < 8; ++i) {
            const uint8_t b = ram_[static_cast<uint16_t>(at + i)];
            pens_[2 * i] = b >> 4;
            pens_[2 * i + 1] = b & 0x0F;
        }
        cost += 8 * 4;
    }
    const int bpp = ((sprctl0_ >> 6) & 3) + 1;
    const int type = sprctl0_ & 7;
    const bool hflip = sprctl0_ & 0x20, vflip = sprctl0_ & 0x10;
    const bool literal = sprctl1_ & 0x80;
    const bool collide = !(sprcoll_ & 0x20) && !(sprsys_ & 0x20) && type != 1 && type != 5;
    const uint8_t collNumber = sprcoll_ & 0x0F;
    uint8_t collMax = 0;
    const uint16_t vidbas = sreg(kVidBas), collbas = sreg(kCollBas);
    const int16_t originX = static_cast<int16_t>(sreg(kHPosStrt) - sreg(kHOff));
    const int16_t originY = static_cast<int16_t>(sreg(kVPosStrt) - sreg(kVOff));

    auto plot = [&](int x, int y, uint8_t pix) {
        if (x < 0 || x >= kWidth || y < 0 || y >= kHeight) return;
        const uint8_t pen = pens_[pix & 0x0F];
        // The background types draw pen 0 too; the boundary ones leave 15 undrawn (it still
        // collides); the rest leave 0 transparent.
        const bool background = type == 0 || type == 1;
        if (!background && pen == 0) return;
        const uint16_t vaddr = static_cast<uint16_t>(vidbas + y * 80 + x / 2);
        const bool high = !(x & 1);
        const bool boundaryEdge = (type == 2 || type == 3) && pen == 0x0F;
        if (!boundaryEdge) {
            uint8_t value = pen;
            if (type == 6) value ^= high ? ram_[vaddr] >> 4 : ram_[vaddr] & 0x0F;  // XOR
            ram_[vaddr] = high ? static_cast<uint8_t>((ram_[vaddr] & 0x0F) | value << 4)
                               : static_cast<uint8_t>((ram_[vaddr] & 0xF0) | (value & 0x0F));
        }
        // Collisions: the highest number already there, and this sprite's number left;
        // the shadow types' pen 14 does not collide.
        const bool shadow = type == 0 || type == 2 || type == 6 || type == 7;
        if (collide && !(shadow && pen == 0x0E)) {
            const uint16_t caddr = static_cast<uint16_t>(collbas + y * 80 + x / 2);
            const uint8_t c = high ? ram_[caddr] >> 4 : ram_[caddr] & 0x0F;
            if (c > collMax) collMax = c;
            ram_[caddr] = high ? static_cast<uint8_t>((ram_[caddr] & 0x0F) | collNumber << 4)
                               : static_cast<uint8_t>((ram_[caddr] & 0xF0) | collNumber);
        }
        ++cost;
    };

    // The four quadrants from the one SPRCTL1 starts at: right and down, right and up, left
    // and up, left and down (each mirrored by the flips); a line whose offset byte is 1
    // starts the next quadrant, 0 ends the sprite.
    // What the sprite hit, left in its block for the game.
    auto finish = [&] {
        if (collide) ram_[static_cast<uint16_t>(sreg(kScbAdr) + sreg(kCollOff))] = collMax;
    };
    uint16_t data = sreg(kSprDLine);
    int quadrant = sprctl1_ & 3;
    for (int q = 0; q < 4; ++q, quadrant = (quadrant + 1) & 3) {
        int hdir = quadrant == 0 || quadrant == 1 ? 1 : -1;
        int vdir = quadrant == 0 || quadrant == 3 ? 1 : -1;
        if (hflip) hdir = -hdir;
        if (vflip) vdir = -vdir;
        uint16_t hsiz = sreg(kSprHSiz), vsiz = sreg(kSprVSiz);
        int y = originY + (vdir < 0 ? -1 : 0);
        int xShift = 0, tiltAcc = 0;
        int vacc = vdir < 0 ? sreg(kVSizOff) : 0;
        for (int guard = 0; guard < 1024; ++guard) {
            const uint8_t offset = ram_[data];
            cost += 4;
            if (offset == 0) {
                finish();
                return;
            }
            if (offset == 1) {
                data = static_cast<uint16_t>(data + 1);
                break;
            }
            const uint16_t lineStart = static_cast<uint16_t>(data + 1), lineEnd = static_cast<uint16_t>(data + offset);
            vacc += vsiz;
            const int rows = vacc >> 8;
            vacc &= 0xFF;
            for (int k = 0; k < rows; ++k) {
                if (y >= 0 && y < kHeight) {
                    // The line's pixels: a bit stream, literal or in packets.
                    uint32_t bitBuf = 0;
                    int bits = 0;
                    uint16_t p = lineStart;
                    auto take = [&](int n, int* out) {
                        while (bits < n) {
                            if (p == lineEnd) return false;
                            bitBuf = bitBuf << 8 | ram_[p];
                            p = static_cast<uint16_t>(p + 1);
                            bits += 8;
                            cost += 2;
                        }
                        *out = static_cast<int>((bitBuf >> (bits - n)) & ((1u << n) - 1));
                        bits -= n;
                        return true;
                    };
                    int x = originX + xShift + (hdir < 0 ? -1 : 0);
                    int hacc = hdir < 0 ? sreg(kHSizOff) : 0;
                    auto emit = [&](int pix) {
                        hacc += hsiz;
                        const int n = hacc >> 8;
                        hacc &= 0xFF;
                        for (int i = 0; i < n; ++i, x += hdir) plot(x, y, static_cast<uint8_t>(pix));
                    };
                    int v = 0;
                    if (literal) {
                        while (take(bpp, &v)) emit(v);
                    } else {
                        for (int lim = 0; lim < 256; ++lim) {
                            int lit = 0, count = 0;
                            if (!take(1, &lit) || !take(4, &count)) break;
                            if (!lit && count == 0) break;  // the line's end
                            if (lit) {
                                for (int i = 0; i <= count; ++i)
                                    if (take(bpp, &v)) emit(v);
                            } else if (take(bpp, &v)) {
                                for (int i = 0; i <= count; ++i) emit(v);
                            }
                        }
                    }
                }
                y += vdir;
                // Stretch and tilt, a line at a time.
                hsiz = static_cast<uint16_t>(hsiz + sreg(kStretch));
                if (sprsys_ & 0x10) vsiz = static_cast<uint16_t>(vsiz + sreg(kStretch));
                tiltAcc += static_cast<int16_t>(sreg(kTilt));
                xShift += tiltAcc >> 8;
                tiltAcc &= 0xFF;
            }
            data = lineEnd;
        }
    }
    finish();
}

uint32_t Lynx::checksum() { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_.data(), ram_.size())); }

uint32_t Lynx::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    uint32_t n = 0;
    for (; n < count && address + n < 0x10000; ++n) buffer[n] = ram_[address + n];
    return n;
}

std::string Lynx::stateError(StateError e) const {
    switch (e) {
        case StateError::NotAState: return plum::tr("el archivo no es un estado de Lynx");
        case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
        case StateError::OtherGame: return plum::tr("el estado es de otro cartucho");
        default: return plum::tr("el estado está dañado");
    }
}

namespace {
template <class Ar, class Counter, class Channel>
void serializeMikeyCounters(Ar& ar, Counter (&counters)[12], Channel (&channels)[4]) {
    for (auto& c : counters) ar(c.backup, c.ctla, c.count, c.ctlb);
    for (auto& c : channels) ar(c.volume, c.output, c.feedback, c.shift);
}
}  // namespace

void Lynx::saveBlocks(StateBlocks& blocks) {
    blocks.add("LXCP", [&](plum::StateWriter& w) { cpu_.serialize(w); });
    blocks.add("LXRM", [&](plum::StateWriter& w) { w(ram_, mapctl_); });
    blocks.add("LXMK", [&](plum::StateWriter& w) {
        serializeMikeyCounters(w, counters_, channels_);
        w(pending_, dispctl_, pbkup_, iodir_, iodat_, sysctl1_, serctl_, mstereo_, dispadr_, lineAdr_, green_, bluered_, lineCount_,
          lastLines_, us_, subTick_, sleeping_);
    });
    blocks.add("LXSZ", [&](plum::StateWriter& w) {
        w(suzy_, math_, mathOverflow_, lastCarry_, sprctl0_, sprctl1_, sprcoll_, sprsys_, sprgo_, suzyBusEn_, pens_);
    });
    blocks.add("LXCA", [&](plum::StateWriter& w) { w(shifter_, counter_, strobe_, addrData_); });
}

bool Lynx::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("LXCP")) cpu_.serialize(r);
    else if (id == fourcc("LXRM")) r(ram_, mapctl_);
    else if (id == fourcc("LXMK")) {
        serializeMikeyCounters(r, counters_, channels_);
        r(pending_, dispctl_, pbkup_, iodir_, iodat_, sysctl1_, serctl_, mstereo_, dispadr_, lineAdr_, green_, bluered_, lineCount_,
          lastLines_, us_, subTick_, sleeping_);
    } else if (id == fourcc("LXSZ"))
        r(suzy_, math_, mathOverflow_, lastCarry_, sprctl0_, sprctl1_, sprcoll_, sprsys_, sprgo_, suzyBusEn_, pens_);
    else if (id == fourcc("LXCA")) r(shifter_, counter_, strobe_, addrData_);
    if (r.ok()) updateIrq();
    return r.ok();
}

bool decodeCheatLynx(const std::string& code, plum::CheatPatch* out, std::string* error) {
    const size_t colon = code.find(':');
    auto hex = [](const std::string& s, uint32_t* v) {
        if (s.empty() || s.size() > 4) return false;
        uint32_t n = 0;
        for (char c : s) {
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (d < 0) return false;
            n = n << 4 | static_cast<uint32_t>(d);
        }
        *v = n;
        return true;
    };
    uint32_t a = 0, value = 0;
    if (colon == std::string::npos || !hex(code.substr(0, colon), &a) || !hex(code.substr(colon + 1), &value) || value > 0xFF) {
        if (error) *error = plum::tr("un código de Lynx es una dirección de la RAM y su byte: XXXX:YY");
        return false;
    }
    out->address = a;
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plumatari
