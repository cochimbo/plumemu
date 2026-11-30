#include "sound_font.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace plum {

namespace {

void putName(std::vector<uint8_t>& out, const std::string& s) {
    char buf[20] = {};
    std::memcpy(buf, s.data(), std::min<size_t>(s.size(), 19));
    out.insert(out.end(), buf, buf + 20);
}
void put16(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v));
    out.push_back(static_cast<uint8_t>(v >> 8));
}
void put32le(std::vector<uint8_t>& out, uint32_t v) {
    put16(out, v & 0xFFFF);
    put16(out, v >> 16);
}
void chunk(std::vector<uint8_t>& out, const char* id, const std::vector<uint8_t>& body) {
    out.insert(out.end(), id, id + 4);
    put32le(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    if (body.size() & 1) out.push_back(0);
}
std::vector<uint8_t> list(const char* type, const std::vector<uint8_t>& body) {
    std::vector<uint8_t> out(type, type + 4);
    out.insert(out.end(), body.begin(), body.end());
    return out;
}
std::vector<uint8_t> text(const std::string& s) {
    std::vector<uint8_t> b(s.begin(), s.end());
    b.push_back(0);
    if (b.size() & 1) b.push_back(0);
    return b;
}

}  // namespace

int Sf2::addSample(const std::string& name, const std::vector<int16_t>& data, double rate, int rootKey, bool looped,
                   uint32_t loopStart) {
    SampleHeader h{};
    h.name = name;
    h.start = static_cast<uint32_t>(pcm.size());
    pcm.insert(pcm.end(), data.begin(), data.end());
    h.end = static_cast<uint32_t>(pcm.size());
    // A loop must be some samples long; a sample that does not loop gets one at its end.
    if (looped && data.size() - loopStart >= 2) {
        h.loopStart = h.start + loopStart;
        h.loopEnd = h.end;
    } else {
        h.loopStart = h.end > h.start + 2 ? h.end - 2 : h.start;
        h.loopEnd = h.end;
    }
    pcm.insert(pcm.end(), 46, 0);
    const double r = std::clamp(rate, 400.0, 200000.0);
    h.rate = static_cast<uint32_t>(std::lround(r));
    h.pitch = static_cast<uint8_t>(rootKey);
    h.correction = static_cast<int8_t>(std::clamp(std::lround(1200.0 * std::log2(r / h.rate)), -99L, 99L));
    samples.push_back(h);
    return static_cast<int>(samples.size()) - 1;
}


std::vector<uint8_t> Sf2::write(const std::string& name) {
    std::vector<uint8_t> info;
    chunk(info, "ifil", {2, 0, 1, 0});
    chunk(info, "isng", text("EMU8000"));
    chunk(info, "INAM", text(name));
    chunk(info, "ISFT", text("plumemu"));
    std::vector<uint8_t> sdta;
    {
        std::vector<uint8_t> smpl;
        smpl.reserve(pcm.size() * 2);
        for (int16_t v : pcm) put16(smpl, static_cast<uint16_t>(v));
        chunk(sdta, "smpl", smpl);
    }
    std::vector<uint8_t> phdr, pbag, pmod, pgen, inst, ibag, imod, igen, shdr;
    std::sort(presets.begin(), presets.end(), [](const Preset& a, const Preset& b) {
        return a.bank != b.bank ? a.bank < b.bank : a.program < b.program;
    });
    int bag = 0;
    for (const Preset& p : presets) {
        putName(phdr, p.name);
        put16(phdr, static_cast<uint32_t>(p.program));
        put16(phdr, static_cast<uint32_t>(p.bank));
        put16(phdr, static_cast<uint32_t>(bag));
        put32le(phdr, 0);
        put32le(phdr, 0);
        put32le(phdr, 0);
        put16(pbag, static_cast<uint32_t>(bag));  // its one zone: the instrument
        put16(pbag, 0);
        put16(pgen, 41);
        put16(pgen, static_cast<uint32_t>(p.instrument));
        ++bag;
    }
    // The terminal record points past the last zone: a reader takes each preset's zones as
    // up to the next record's.
    putName(phdr, "EOP");
    put16(phdr, 0);
    put16(phdr, 0);
    put16(phdr, static_cast<uint32_t>(bag));
    phdr.insert(phdr.end(), 12, 0);
    put16(pbag, static_cast<uint32_t>(bag));
    put16(pbag, 0);
    pmod.insert(pmod.end(), 10, 0);
    pgen.insert(pgen.end(), 4, 0);
    int ibagN = 0, igenN = 0;
    for (const Instrument& in : instruments) {
        putName(inst, in.name);
        put16(inst, static_cast<uint32_t>(ibagN));
        for (const Zone& z : in.zones) {
            put16(ibag, static_cast<uint32_t>(igenN));
            put16(ibag, 0);
            for (const Gen& g : z.gens) {
                put16(igen, g.op);
                put16(igen, g.amount);
                ++igenN;
            }
            ++ibagN;
        }
    }
    putName(inst, "EOI");
    put16(inst, static_cast<uint32_t>(ibagN));
    put16(ibag, static_cast<uint32_t>(igenN));
    put16(ibag, 0);
    imod.insert(imod.end(), 10, 0);
    igen.insert(igen.end(), 4, 0);
    for (const SampleHeader& h : samples) {
        putName(shdr, h.name);
        put32le(shdr, h.start);
        put32le(shdr, h.end);
        put32le(shdr, h.loopStart);
        put32le(shdr, h.loopEnd);
        put32le(shdr, h.rate);
        shdr.push_back(h.pitch);
        shdr.push_back(static_cast<uint8_t>(h.correction));
        put16(shdr, 0);
        put16(shdr, 1);  // mono
    }
    putName(shdr, "EOS");
    shdr.insert(shdr.end(), 26, 0);
    std::vector<uint8_t> pdta;
    chunk(pdta, "phdr", phdr);
    chunk(pdta, "pbag", pbag);
    chunk(pdta, "pmod", pmod);
    chunk(pdta, "pgen", pgen);
    chunk(pdta, "inst", inst);
    chunk(pdta, "ibag", ibag);
    chunk(pdta, "imod", imod);
    chunk(pdta, "igen", igen);
    chunk(pdta, "shdr", shdr);
    std::vector<uint8_t> body = {'s', 'f', 'b', 'k'};
    chunk(body, "LIST", list("INFO", info));
    chunk(body, "LIST", list("sdta", sdta));
    chunk(body, "LIST", list("pdta", pdta));
    std::vector<uint8_t> out;
    chunk(out, "RIFF", body);
    return out;
}

uint16_t timecents(double seconds) {
    if (seconds <= 0.001) return static_cast<uint16_t>(static_cast<int16_t>(-12000));
    return static_cast<uint16_t>(static_cast<int16_t>(std::clamp(1200.0 * std::log2(seconds), -12000.0, 8000.0)));
}

}  // namespace plum
