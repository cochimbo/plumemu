// The 7800's bus, MARIA, the RIOT, the frames and the sound.
#include "atari7800.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "core/i18n.h"
#include "miniz.h"
#include "palette.h"

namespace plumatari {

namespace {

constexpr uint8_t kTimerShifts[4] = {0, 3, 6, 10};
// MARIA's registers, as offsets from 20.
constexpr int kBackground = 0x00, kWsync = 0x04, kMstat = 0x08, kDpph = 0x0C, kDppl = 0x10, kCharBase = 0x14, kCtrl = 0x1C;
// When in a line MARIA takes the bus (the processor runs the line's first 7 cycles), and
// what its reads cost, in its clocks.
constexpr int kDmaStart = 28;
constexpr int kDmaStartup = 16, kHeader4 = 8, kHeader5 = 10, kGraphicByte = 3, kZoneEnd = 24;

}  // namespace

const Atari7800::StateFormat Atari7800::kStateFormat{0x38374C50 /* "PL78" */, 1, 1u << 20, 0};

Atari7800::Atari7800() : frame_(std::make_unique<plum::VideoFrame>()) {}

bool Atari7800::loadRom(std::vector<uint8_t> data, std::string* error) {
    const uint32_t crc = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, data.data(), data.size()));
    if (!cart_.load(std::move(data), error)) return false;
    romCrc_ = crc;
    pal_ = cart_.pal();
    difficulty_[0] = difficulty_[1] = false;
    powerCycle();
    return true;
}

double Atari7800::refreshRate() const {
    return (pal_ ? kPalClockHz : kNtscClockHz) / (static_cast<double>(kLineClocks) * (pal_ ? kPalLines : kNtscLines));
}

void Atari7800::reset() {
    tia_.reset();
    pokey_.reset();
    cart_.reset();
    std::memset(regs_, 0, sizeof regs_);
    // DMA off until the game turns it on, as the BIOS leaves it.
    regs_[kCtrl] = 0x60;
    dll_ = dl_ = 0;
    offset_ = 0;
    dli_ = h16_ = h8_ = writeMode_ = wsync_ = false;
    line_ = clock_ = 0;
    dmaDone_ = frameDone_ = false;
    tiaPhase_ = cpuPhase_ = 0;
    timer_ = 0;
    timerShift_ = 10;
    timerCount_ = 1024;
    timerFired_ = timerFast_ = false;
    swacnt_ = swbcnt_ = swchaOut_ = swchbOut_ = 0;
    samplePhase_ = 0;
    pokeySum_ = pokeyCount_ = 0;
    tiaSamples_ = 0;
    tia_.audio().clear();
    pokeyAudio_.clear();
    cpu_.state() = M6502::State{};
    cpu_.reset();
    forgetLoadedThumbnail();
}

void Atari7800::powerCycle() {
    std::memset(ram_, 0, sizeof ram_);
    std::memset(riotRam_, 0, sizeof riotRam_);
    reset();
}

// ---- The bus.

bool Atari7800::slow(uint16_t a) const {
    if (a < 0x200) return (a & 0xFF) < 0x20;     // the TIA
    return (a & 0xFB80) == 0x0280 || (a & 0xFF80) == 0x0480;  // the RIOT's ports and RAM
}

uint8_t Atari7800::peek(uint16_t a) const {
    if (a >= 0x4000) return cart_.pokey(a) ? 0 : cart_.read(a);
    if (a >= 0x2000) return ram_[0x800 + (a & 0x7FF)];
    if (a >= 0x1800) return ram_[a - 0x1800];
    if (a < 0x200) return (a & 0xFF) < 0x40 ? 0 : ram_[0x800 + (a & 0x1FF)];
    if ((a & 0xFF80) == 0x0480 && !(cart_.pokeyAt450() && (a & 0xFFF0) == 0x0450)) return riotRam_[a & 0x7F];
    return 0;
}

uint8_t Atari7800::read(uint16_t a) {
    // WSYNC holds the processor (its RDY line) on its next read, to the next line.
    while (wsync_) advance(4);
    advance(slow(a) ? 6 : 4);
    if (a < 0x200) {
        const uint8_t r = a & 0xFF;
        if (r < 0x20) return tia_.read(r, 0);
        if (r < 0x40) return r - 0x20 == kMstat ? static_cast<uint8_t>(line_ < kFirstLine || line_ >= kFirstLine + (pal_ ? kPalHeight : kNtscHeight) ? 0x80 : 0) : 0;
    }
    if (a >= 0x4000 && cart_.pokey(a)) return pokey_.read(a & 0x0F);
    if (cart_.pokeyAt450() && (a & 0xFFF0) == 0x0450) return pokey_.read(a & 0x0F);
    if ((a & 0xFF80) == 0x0280) return riotRead(a);
    return peek(a);
}

void Atari7800::write(uint16_t a, uint8_t v) {
    advance(slow(a) ? 6 : 4);
    if (a >= 0x4000) {
        if (cart_.pokey(a)) pokey_.write(a & 0x0F, v);
        else cart_.write(a, v);
    } else if (a >= 0x2000) {
        ram_[0x800 + (a & 0x7FF)] = v;
    } else if (a >= 0x1800) {
        ram_[a - 0x1800] = v;
    } else if (a < 0x200) {
        const uint8_t r = a & 0xFF;
        if (r < 0x20) tia_.write(r, v);
        else if (r < 0x40) {
            regs_[r - 0x20] = v;
            if (r - 0x20 == kWsync) wsync_ = true;
        } else ram_[0x800 + (a & 0x1FF)] = v;
    } else if (cart_.pokeyAt450() && (a & 0xFFF0) == 0x0450) {
        pokey_.write(a & 0x0F, v);
    } else if ((a & 0xFF80) == 0x0280) {
        riotWrite(a, v);
    } else if ((a & 0xFF80) == 0x0480) {
        riotRam_[a & 0x7F] = v;
    }
}

// ---- The RIOT.

uint8_t Atari7800::swcha() const {
    auto stick = [](const plum::PadState& p) {
        return static_cast<uint8_t>(~(p.right << 3 | p.left << 2 | p.down << 1 | (p.up ? 1 : 0)) & 0x0F);
    };
    const uint8_t in = static_cast<uint8_t>(stick(pads_[0]) << 4 | stick(pads_[1]));
    return static_cast<uint8_t>((in & ~swacnt_) | (swchaOut_ & swacnt_));
}

uint8_t Atari7800::swchb() const {
    const uint8_t in = static_cast<uint8_t>((pads_[0].start ? 0 : 0x01) | (pads_[0].select ? 0 : 0x02) | (pads_[0].x ? 0 : 0x08) |
                                            0x14 | (difficulty_[0] ? 0x40 : 0) | (difficulty_[1] ? 0x80 : 0));
    return static_cast<uint8_t>((in & ~swbcnt_) | (swchbOut_ & swbcnt_));
}

uint8_t Atari7800::riotRead(uint16_t a) {
    if (a & 0x04) {
        if (a & 0x01) return static_cast<uint8_t>(timerFired_ ? 0x80 : 0);
        timerFired_ = false;
        return timer_;
    }
    switch (a & 0x03) {
        case 0: return swcha();
        case 1: return swacnt_;
        case 2: return swchb();
        default: return swbcnt_;
    }
}

void Atari7800::riotWrite(uint16_t a, uint8_t v) {
    if (a & 0x04) {
        if (a & 0x10) {
            timer_ = v;
            timerShift_ = kTimerShifts[a & 0x03];
            timerCount_ = 1;
            timerFired_ = timerFast_ = false;
        }
        return;
    }
    switch (a & 0x03) {
        case 0: swchaOut_ = v; break;
        case 1: swacnt_ = v; break;
        case 2: swchbOut_ = v; break;
        default: swbcnt_ = v; break;
    }
}

void Atari7800::setPads(const plum::PadState& one, const plum::PadState& two) {
    pads_[0] = one;
    pads_[1] = two;
    // One-button games read INPT4/5; two-button ones INPT0-3, the right button and the left.
    for (int p = 0; p < 2; ++p) {
        const plum::PadState& s = pads_[p];
        tia_.setFire(p, s.a || s.b);
        tia_.setPaddle(2 * p, s.a);
        tia_.setPaddle(2 * p + 1, s.b);
    }
    if (one.l && !lastL_) difficulty_[0] = !difficulty_[0];
    if (one.r && !lastR_) difficulty_[1] = !difficulty_[1];
    lastL_ = one.l;
    lastR_ = one.r;
}

// ---- Time.

void Atari7800::advance(int clocks) {
    for (int i = 0; i < clocks; ++i) {
        if (++tiaPhase_ == 2) {
            tiaPhase_ = 0;
            tia_.tick();
            if (tia_.audio().size() != tiaSamples_) {
                tiaSamples_ = tia_.audio().size();
                pokeyAudio_.push_back(static_cast<uint8_t>(pokeyCount_ ? pokeySum_ / pokeyCount_ : 0));
                pokeySum_ = pokeyCount_ = 0;
            }
        }
        if (++cpuPhase_ == 4) {
            cpuPhase_ = 0;
            if (--timerCount_ == 0) {
                if (timer_ == 0) timerFired_ = timerFast_ = true;
                --timer_;
                timerCount_ = timerFast_ ? 1 : static_cast<uint16_t>(1u << timerShift_);
            }
            if (cart_.pokeyAt4000() || cart_.pokeyAt450()) {
                pokey_.tick();
                pokeySum_ += pokey_.output();
                ++pokeyCount_;
            }
        }
        if (++clock_ == kLineClocks) {
            clock_ = 0;
            startLine();
        }
        if (!dmaDone_ && clock_ >= kDmaStart) {
            dmaDone_ = true;
            dma();
        }
    }
}

void Atari7800::startLine() {
    wsync_ = false;
    dmaDone_ = false;
    if (++line_ >= (pal_ ? kPalLines : kNtscLines)) line_ = 0;
    // A frame ends with its picture, as the vertical blank starts.
    if (line_ == kFirstLine + (pal_ ? kPalHeight : kNtscHeight)) frameDone_ = true;
}

// ---- MARIA.

void Atari7800::dma() {
    const int height = pal_ ? kPalHeight : kNtscHeight;
    const bool on = (regs_[kCtrl] & 0x60) == 0x40;
    auto nextZone = [&] {
        const uint8_t b0 = peek(dll_);
        dl_ = static_cast<uint16_t>(peek(static_cast<uint16_t>(dll_ + 1)) << 8 | peek(static_cast<uint16_t>(dll_ + 2)));
        dll_ = static_cast<uint16_t>(dll_ + 3);
        dli_ = b0 & 0x80;
        h16_ = b0 & 0x40;
        h8_ = b0 & 0x20;
        offset_ = b0 & 0x0F;
    };
    if (line_ == kFirstLine - 1) {
        // The last line of the blank: the display list list's first entry.
        if (on) {
            dll_ = static_cast<uint16_t>(regs_[kDpph] << 8 | regs_[kDppl]);
            nextZone();
            advance(kZoneEnd);
        }
        return;
    }
    if (line_ < kFirstLine || line_ >= kFirstLine + height) return;
    uint32_t* row = &frame_->rgba[static_cast<size_t>(line_ - kFirstLine) * plum::VideoFrame::kMaxWidth];
    if (!on) {
        lineBuf_.fill(0);
        if (drawing_) finishRow(line_ - kFirstLine);
        return;
    }
    int cost = drawLine(row);
    bool interrupt = false;
    if (offset_ == 0) {
        // The zone's last line: its interrupt, if it asks for one, once the reads are done,
        // and the next zone.
        interrupt = dli_;
        nextZone();
        cost += kZoneEnd;
    } else {
        --offset_;
    }
    advance(std::min(cost, kLineClocks - kDmaStart - 8));
    if (interrupt) {
        cpu_.setNmi(true);
        cpu_.setNmi(false);
    }
}

int Atari7800::drawLine(uint32_t*) {
    lineBuf_.fill(0);
    int cost = kDmaStartup;
    uint16_t a = dl_;
    const bool twoByteChars = regs_[kCtrl] & 0x10;
    for (int guard = 0; guard < 128; ++guard) {
        const uint8_t b1 = peek(static_cast<uint16_t>(a + 1));
        if ((b1 & 0x5F) == 0) break;  // the list's end
        uint8_t low, high, pw, hpos;
        bool indirect = false;
        if ((b1 & 0x1F) == 0) {  // a five-byte header: the write mode and character maps
            low = peek(a);
            high = peek(static_cast<uint16_t>(a + 2));
            pw = peek(static_cast<uint16_t>(a + 3));
            hpos = peek(static_cast<uint16_t>(a + 4));
            writeMode_ = b1 & 0x80;
            indirect = b1 & 0x20;
            a = static_cast<uint16_t>(a + 5);
            cost += kHeader5;
        } else {
            low = peek(a);
            pw = b1;
            high = peek(static_cast<uint16_t>(a + 2));
            hpos = peek(static_cast<uint16_t>(a + 3));
            a = static_cast<uint16_t>(a + 4);
            cost += kHeader4;
        }
        const int width = (pw & 0x1F) ? 32 - (pw & 0x1F) : 32;
        const uint8_t palette = static_cast<uint8_t>(pw >> 5);
        int x = hpos;
        auto graphic = [&](uint16_t g) -> uint8_t {
            cost += kGraphicByte;
            if ((h16_ && (g & 0x9000) == 0x9000) || (h8_ && (g & 0x8800) == 0x8800)) return 0;
            return peek(g);
        };
        if (!indirect) {
            const uint16_t base = static_cast<uint16_t>(((high + offset_) & 0xFF) << 8 | low);
            for (int i = 0; i < width; ++i) drawByte(x, graphic(static_cast<uint16_t>(base + i)), palette, false);
        } else {
            const uint16_t map = static_cast<uint16_t>(high << 8 | low);
            const uint16_t chars = static_cast<uint16_t>(((regs_[kCharBase] + offset_) & 0xFF) << 8);
            for (int i = 0; i < width; ++i) {
                cost += kGraphicByte;
                const uint8_t c = peek(static_cast<uint16_t>(map + i));
                for (int k = 0; k < (twoByteChars ? 2 : 1); ++k)
                    drawByte(x, graphic(static_cast<uint16_t>(chars + c + k)), palette, true);
            }
        }
    }
    if (drawing_) finishRow(line_ - kFirstLine);
    return cost;
}

void Atari7800::put(int hx, uint8_t v, bool indirect) {
    hx &= 0x1FF;
    if (hx >= kWidth) return;
    if (v & 3) lineBuf_[static_cast<size_t>(hx)] = static_cast<uint8_t>(v | 0x20 | (indirect ? 0x40 : 0));
    else if (regs_[kCtrl] & 0x04) lineBuf_[static_cast<size_t>(hx)] = 0;  // kangaroo mode: no transparency
}

// One byte of an object at x (in 160ths of the line), in the read mode CTRL sets and the
// write mode the last five-byte header set.
void Atari7800::drawByte(int& x, uint8_t b, uint8_t pal, bool ind) {
    const int rm = regs_[kCtrl] & 0x03;
    const int hx = (x & 0xFF) * 2;
    if (rm < 2) {
        if (!writeMode_) {  // 160A: four pixels of two bits
            for (int i = 0; i < 4; ++i) {
                const int c = (b >> (6 - 2 * i)) & 3;
                const uint8_t v = static_cast<uint8_t>(c ? pal * 4 + c : 0);
                put(hx + 2 * i, v, ind);
                put(hx + 2 * i + 1, v, ind);
            }
            x += 4;
        } else {  // 160B: two pixels of four bits, two of them the palette's
            for (int i = 0; i < 2; ++i) {
                const int c = (b >> (6 - 2 * i)) & 3, pp = (b >> (2 - 2 * i)) & 3;
                const uint8_t v = static_cast<uint8_t>(c ? ((pal & 4) | pp) * 4 + c : 0);
                put(hx + 2 * i, v, ind);
                put(hx + 2 * i + 1, v, ind);
            }
            x += 2;
        }
    } else if (rm == 2) {
        if (writeMode_) {  // 320B: four pixels, each two bits from the byte's halves
            for (int i = 0; i < 4; ++i) {
                const int c = ((b >> (7 - i)) & 1) << 1 | ((b >> (3 - i)) & 1);
                put(hx + i, static_cast<uint8_t>(c ? pal * 4 + c : 0), ind);
            }
            x += 2;
        } else {  // 320D: eight pixels, the palette's low bits their colour's other bit
            for (int i = 0; i < 8; ++i) {
                const int c = ((b >> (7 - i)) & 1) << 1 | ((pal >> ((i & 1) ? 0 : 1)) & 1);
                put(hx + i, static_cast<uint8_t>(c ? (pal & 4) * 4 + c : 0), ind);
            }
            x += 4;
        }
    } else {
        if (!writeMode_) {  // 320A: eight pixels, on or off
            for (int i = 0; i < 8; ++i) put(hx + i, static_cast<uint8_t>((b >> (7 - i)) & 1 ? pal * 4 + 2 : 0), ind);
            x += 4;
        } else {  // 320C: four pixels, on or off, with the palette in the low bits
            for (int i = 0; i < 4; ++i) {
                const int p = (pal & 4) | ((b >> (i < 2 ? 2 : 0)) & 3);
                put(hx + i, static_cast<uint8_t>((b >> (7 - i)) & 1 ? p * 4 + 2 : 0), ind);
            }
            x += 2;
        }
    }
}

void Atari7800::finishRow(int y) {
    using plum::Layer;
    using plum::Pixel;
    using plum::Shade;
    plum::VideoFrame& f = *frame_;
    const bool kill = regs_[kCtrl] & 0x80;
    auto color = [&](uint8_t r) {
        const uint8_t c = regs_[r];
        return 0xFF000000u | mariaColor(kill ? (c & 0x0F) : c, pal_);
    };
    const uint32_t back = color(kBackground);
    for (int x = 0; x < kWidth; ++x) {
        const size_t i = static_cast<size_t>(y) * plum::VideoFrame::kMaxWidth + static_cast<size_t>(x);
        const uint8_t v = lineBuf_[static_cast<size_t>(x)];
        const bool drawn = v & 0x20;
        const uint32_t rgb = drawn ? color(v & 0x1F) : back;
        // Character maps (the backgrounds games build of them) behind, objects in front.
        const Layer layer = !drawn ? Layer::Backdrop : (v & 0x40) ? Layer::Back : Layer::Sprite;
        const Pixel info{static_cast<uint8_t>(drawn ? regs_[v & 0x1F] : regs_[kBackground]), layer, false, Shade::Normal,
                         static_cast<uint16_t>(v & 0x1F)};
        f.rgba[i] = rgb;
        f.info[i] = info;
        f.planeB[i] = layer == Layer::Back ? rgb : 0;
        f.planeBInfo[i] = layer == Layer::Back ? info : Pixel{};
        f.planeA[i] = 0;
        f.planeAInfo[i] = Pixel{};
        f.sprites[i] = layer == Layer::Sprite ? rgb : 0;
        f.spriteInfo[i] = layer == Layer::Sprite ? info : Pixel{};
    }
    f.backdrop[static_cast<size_t>(y)] = back;
    f.lines[static_cast<size_t>(y)] = plum::VideoFrame::Line{0, 0, true};
}

// ---- Frames and sound.

void Atari7800::runFrame() {
    if (!loaded()) return;
    frameDone_ = false;
    int guard = 0;
    while (!frameDone_ && ++guard < 400000) {
        if (cpu_.state().jammed) advance(4);
        else cpu_.step();
    }
    plum::VideoFrame& f = *frame_;
    const int height = pal_ ? kPalHeight : kNtscHeight;
    f.width = kWidth;
    f.height = height;
    f.aspectLines = height;
    f.screenAspect = 0;
    f.oneBackground = true;
    f.interlaced = false;
    f.wideLeft = f.wideRight = 0;
    f.frameNumber = frames_;
    tia_.startFrame();
    mixAudio();
    for (const plum::CheatPatch& c : cheats_)
        if (c.address < kRamSize && (c.compare < 0 || ram_[c.address] == c.compare)) ram_[c.address] = static_cast<uint8_t>(c.value);
    ++frames_;
}

void Atari7800::mixAudio() {
    std::vector<uint8_t>& in = tia_.audio();
    const double tiaRate = (pal_ ? kPalClockHz : kNtscClockHz) / 2.0 / Tia::kLineClocks * 2.0;
    const double step = sampleRate_ / tiaRate;
    double acc = 0;
    int n = 0;
    for (size_t k = 0; k < in.size(); ++k) {
        const uint8_t s = in[k];
        acc += ((s & 0x0F) + (s >> 4)) * 2.0 + (k < pokeyAudio_.size() ? pokeyAudio_[k] : 0);
        ++n;
        samplePhase_ += step;
        while (samplePhase_ >= 1.0) {
            samplePhase_ -= 1.0;
            const double v = n ? acc / n : 0;
            if (n) acc = 0, n = 0;
            dc_ += (v - dc_) * 0.001;
            const int16_t out = static_cast<int16_t>(std::clamp((v - dc_) * 450.0, -32768.0, 32767.0));
            samples_.push_back(out);
            samples_.push_back(out);
        }
    }
    in.clear();
    pokeyAudio_.clear();
    tiaSamples_ = 0;
}

uint32_t Atari7800::checksum() { return static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, ram_, kRamSize)); }

uint32_t Atari7800::readAchievementsMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    uint32_t n = 0;
    for (; n < count && address + n < 0x10000; ++n) buffer[n] = peek(static_cast<uint16_t>(address + n));
    return n;
}

std::string Atari7800::stateError(StateError e) const {
    switch (e) {
        case StateError::NotAState: return plum::tr("el archivo no es un estado de Atari 7800");
        case StateError::Newer: return plum::tr("el estado es de una versión más nueva de plumemu");
        case StateError::OtherGame: return plum::tr("el estado es de otro cartucho");
        default: return plum::tr("el estado está dañado");
    }
}

void Atari7800::saveBlocks(StateBlocks& blocks) {
    blocks.add("A7CP", [&](plum::StateWriter& w) { cpu_.serialize(w); });
    blocks.add("A7TI", [&](plum::StateWriter& w) { tia_.serialize(w); });
    blocks.add("A7PO", [&](plum::StateWriter& w) { pokey_.serialize(w); });
    blocks.add("A7CA", [&](plum::StateWriter& w) { cart_.serialize(w); });
    blocks.add("A7MA", [&](plum::StateWriter& w) { w(regs_, dll_, dl_, offset_, dli_, h16_, h8_, writeMode_, wsync_); });
    blocks.add("A7MM", [&](plum::StateWriter& w) {
        w(ram_, riotRam_, line_, clock_, dmaDone_, tiaPhase_, cpuPhase_, timer_, timerShift_, timerCount_, timerFired_, timerFast_,
          swacnt_, swbcnt_, swchaOut_, swchbOut_, difficulty_[0], difficulty_[1], pal_);
    });
}

bool Atari7800::loadBlock(uint32_t id, plum::StateReader& r) {
    if (id == fourcc("A7CP")) cpu_.serialize(r);
    else if (id == fourcc("A7TI")) tia_.serialize(r);
    else if (id == fourcc("A7PO")) pokey_.serialize(r);
    else if (id == fourcc("A7CA")) cart_.serialize(r);
    else if (id == fourcc("A7MA")) r(regs_, dll_, dl_, offset_, dli_, h16_, h8_, writeMode_, wsync_);
    else if (id == fourcc("A7MM"))
        r(ram_, riotRam_, line_, clock_, dmaDone_, tiaPhase_, cpuPhase_, timer_, timerShift_, timerCount_, timerFired_, timerFast_,
          swacnt_, swbcnt_, swchaOut_, swchbOut_, difficulty_[0], difficulty_[1], pal_);
    return r.ok();
}

bool decodeCheat7800(const std::string& code, plum::CheatPatch* out, std::string* error) {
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
        if (error) *error = plum::tr("un código de Atari 7800 es una dirección de la RAM y su byte: XXXX:YY");
        return false;
    }
    int offset = -1;
    if (a >= 0x1800 && a < 0x2000) offset = static_cast<int>(a - 0x1800);
    else if (a >= 0x2000 && a < 0x4000) offset = 0x800 + static_cast<int>(a & 0x7FF);
    else if ((a >= 0x40 && a < 0x100) || (a >= 0x140 && a < 0x200)) offset = 0x800 + static_cast<int>(a);
    if (offset < 0) {
        if (error) *error = plum::tr("la dirección no es de la RAM (1800-27FF)");
        return false;
    }
    out->address = static_cast<uint32_t>(offset);
    out->value = static_cast<uint16_t>(value);
    out->byte = true;
    out->ram = true;
    return true;
}

}  // namespace plumatari
