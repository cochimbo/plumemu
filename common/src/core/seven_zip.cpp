#include "seven_zip.h"

#include <algorithm>
#include <cstring>
#include <memory>

#include "core/i18n.h"
#include "miniz.h"

namespace plum {

namespace {

// --- LZMA, as its specification (lzma-specification.txt in the LZMA SDK) describes it ---

class RangeDecoder {
public:
    bool init(const uint8_t* in, size_t size) {
        p_ = in;
        end_ = in + size;
        range_ = 0xFFFFFFFFu;
        code_ = 0;
        if (size < 5 || in[0] != 0) return false;
        ++p_;
        for (int i = 0; i < 4; ++i) code_ = (code_ << 8) | *p_++;
        return code_ != range_;
    }
    int bit(uint16_t& prob) {
        const uint32_t bound = (range_ >> 11) * prob;
        int b;
        if (code_ < bound) {
            range_ = bound;
            prob = static_cast<uint16_t>(prob + ((2048 - prob) >> 5));
            b = 0;
        } else {
            range_ -= bound;
            code_ -= bound;
            prob = static_cast<uint16_t>(prob - (prob >> 5));
            b = 1;
        }
        normalize();
        return b;
    }
    uint32_t direct(int bits) {
        uint32_t r = 0;
        while (bits--) {
            range_ >>= 1;
            code_ -= range_;
            const uint32_t t = 0u - (code_ >> 31);
            code_ += range_ & t;
            normalize();
            r = (r << 1) + (t + 1);
        }
        return r;
    }
    bool overrun() const { return overrun_; }

private:
    void normalize() {
        if (range_ < (1u << 24)) {
            range_ <<= 8;
            uint8_t next = 0;
            if (p_ < end_) next = *p_++;
            else overrun_ = true;
            code_ = (code_ << 8) | next;
        }
    }
    const uint8_t* p_ = nullptr;
    const uint8_t* end_ = nullptr;
    uint32_t range_ = 0, code_ = 0;
    bool overrun_ = false;
};

template <int Bits>
struct BitTree {
    uint16_t probs[1 << Bits];
    void reset() { std::fill(std::begin(probs), std::end(probs), uint16_t{1024}); }
    uint32_t decode(RangeDecoder& rc) {
        uint32_t m = 1;
        for (int i = 0; i < Bits; ++i) m = (m << 1) + static_cast<uint32_t>(rc.bit(probs[m]));
        return m - (1u << Bits);
    }
};

uint32_t reverseDecode(uint16_t* probs, int bits, RangeDecoder& rc) {
    uint32_t m = 1, symbol = 0;
    for (int i = 0; i < bits; ++i) {
        const int b = rc.bit(probs[m]);
        m = (m << 1) + static_cast<uint32_t>(b);
        symbol |= static_cast<uint32_t>(b) << i;
    }
    return symbol;
}

struct LenDecoder {
    uint16_t choice = 1024, choice2 = 1024;
    BitTree<3> low[16], mid[16];
    BitTree<8> high;
    void reset() {
        choice = choice2 = 1024;
        for (auto& t : low) t.reset();
        for (auto& t : mid) t.reset();
        high.reset();
    }
    uint32_t decode(RangeDecoder& rc, uint32_t posState) {
        if (!rc.bit(choice)) return low[posState].decode(rc);
        if (!rc.bit(choice2)) return 8 + mid[posState].decode(rc);
        return 16 + high.decode(rc);
    }
};

class LzmaDecoder {
public:
    // lc, lp and pb from the properties byte; false if they are out of range.
    bool setProps(uint8_t d) {
        if (d >= 9 * 5 * 5) return false;
        lc_ = d % 9;
        d /= 9;
        lp_ = d % 5;
        pb_ = d / 5;
        literals_.assign(static_cast<size_t>(0x300) << (lc_ + lp_), 1024);
        return true;
    }
    void resetState() {
        std::fill(literals_.begin(), literals_.end(), uint16_t{1024});
        auto fill = [](auto& a) { std::fill(std::begin(a), std::end(a), uint16_t{1024}); };
        fill(isMatch_);
        fill(isRep_);
        fill(isRepG0_);
        fill(isRepG1_);
        fill(isRepG2_);
        fill(isRep0Long_);
        fill(posDecoders_);
        for (auto& t : posSlot_) t.reset();
        align_.reset();
        len_.reset();
        repLen_.reset();
        state_ = 0;
        rep0_ = rep1_ = rep2_ = rep3_ = 0;
    }
    // Decodes until `out` holds `end` bytes, or the end marker. False if the data is bad.
    bool decode(RangeDecoder& rc, std::vector<uint8_t>& out, size_t end, size_t dictStart) {
        const uint32_t pbMask = (1u << pb_) - 1, lpMask = (1u << lp_) - 1;
        while (out.size() < end) {
            const size_t pos = out.size();
            const uint32_t posState = static_cast<uint32_t>(pos) & pbMask;
            if (!rc.bit(isMatch_[(state_ << 4) + posState])) {
                const uint8_t prev = pos > dictStart ? out[pos - 1] : 0;
                uint16_t* probs = &literals_[0x300u * (((static_cast<uint32_t>(pos) & lpMask) << lc_) + (prev >> (8 - lc_)))];
                uint32_t symbol = 1;
                if (state_ >= 7) {
                    if (rep0_ + 1 > pos - dictStart) return false;
                    uint32_t match = out[pos - rep0_ - 1];
                    while (symbol < 0x100) {
                        const uint32_t matchBit = (match >> 7) & 1;
                        match <<= 1;
                        const int b = rc.bit(probs[((1 + matchBit) << 8) + symbol]);
                        symbol = (symbol << 1) | static_cast<uint32_t>(b);
                        if (matchBit != static_cast<uint32_t>(b)) break;
                    }
                }
                while (symbol < 0x100) symbol = (symbol << 1) | static_cast<uint32_t>(rc.bit(probs[symbol]));
                out.push_back(static_cast<uint8_t>(symbol));
                state_ = state_ < 4 ? 0 : state_ < 10 ? state_ - 3 : state_ - 6;
                continue;
            }
            uint32_t len;
            if (rc.bit(isRep_[state_])) {
                if (pos == dictStart) return false;
                if (!rc.bit(isRepG0_[state_])) {
                    if (!rc.bit(isRep0Long_[(state_ << 4) + posState])) {
                        if (rep0_ + 1 > pos - dictStart) return false;
                        state_ = state_ < 7 ? 9 : 11;
                        out.push_back(out[pos - rep0_ - 1]);
                        continue;
                    }
                } else {
                    uint32_t dist;
                    if (!rc.bit(isRepG1_[state_])) {
                        dist = rep1_;
                    } else {
                        if (!rc.bit(isRepG2_[state_])) {
                            dist = rep2_;
                        } else {
                            dist = rep3_;
                            rep3_ = rep2_;
                        }
                        rep2_ = rep1_;
                    }
                    rep1_ = rep0_;
                    rep0_ = dist;
                }
                len = repLen_.decode(rc, posState);
                state_ = state_ < 7 ? 8 : 11;
            } else {
                rep3_ = rep2_;
                rep2_ = rep1_;
                rep1_ = rep0_;
                len = len_.decode(rc, posState);
                state_ = state_ < 7 ? 7 : 10;
                rep0_ = distance(rc, len);
                if (rep0_ == 0xFFFFFFFFu) return !rc.overrun();  // the end marker
            }
            if (rep0_ + 1 > pos - dictStart) return false;
            for (uint32_t n = len + 2; n && out.size() < end; --n) out.push_back(out[out.size() - rep0_ - 1]);
        }
        return !rc.overrun();
    }

private:
    uint32_t distance(RangeDecoder& rc, uint32_t len) {
        const uint32_t lenState = std::min<uint32_t>(len, 3);
        const uint32_t slot = posSlot_[lenState].decode(rc);
        if (slot < 4) return slot;
        const int direct = static_cast<int>(slot >> 1) - 1;
        uint32_t dist = (2 | (slot & 1)) << direct;
        if (slot < 14) return dist + reverseDecode(posDecoders_ + dist - slot, direct, rc);
        dist += rc.direct(direct - 4) << 4;
        return dist + reverseDecode(align_.probs, 4, rc);
    }

    uint32_t lc_ = 3, lp_ = 0, pb_ = 2;
    std::vector<uint16_t> literals_;
    uint16_t isMatch_[12 << 4], isRep_[12], isRepG0_[12], isRepG1_[12], isRepG2_[12], isRep0Long_[12 << 4];
    uint16_t posDecoders_[1 + 114];
    BitTree<6> posSlot_[4];
    BitTree<4> align_;
    LenDecoder len_, repLen_;
    uint32_t state_ = 0, rep0_ = 0, rep1_ = 0, rep2_ = 0, rep3_ = 0;
};

// --- The 7z container (7zFormat.txt in the LZMA SDK) ---

enum : uint8_t {
    kEnd = 0x00, kHeader = 0x01, kArchiveProperties = 0x02, kAdditionalStreamsInfo = 0x03, kMainStreamsInfo = 0x04,
    kFilesInfo = 0x05, kPackInfo = 0x06, kUnpackInfo = 0x07, kSubStreamsInfo = 0x08, kSize = 0x09, kCrc = 0x0A,
    kFolder = 0x0B, kCodersUnpackSize = 0x0C, kNumUnpackStream = 0x0D, kEmptyStream = 0x0E, kEmptyFile = 0x0F,
    kName = 0x11, kEncodedHeader = 0x17, kDummy = 0x19,
};

constexpr uint8_t kSignature[6] = {'7', 'z', 0xBC, 0xAF, 0x27, 0x1C};
// A limit on counts read from the header, so a damaged one cannot ask for the moon.
constexpr uint64_t kMaxCount = 1u << 20;

class Reader {
public:
    Reader(const uint8_t* p, size_t size) : p_(p), end_(p + size) {}
    bool ok() const { return ok_; }
    bool atEnd() const { return p_ >= end_; }
    uint8_t byte() {
        if (p_ >= end_) return ok_ = false, 0;
        return *p_++;
    }
    uint32_t u32() {
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(byte()) << (8 * i);
        return v;
    }
    uint64_t u64() {
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(byte()) << (8 * i);
        return v;
    }
    // 7z's numbers: the first byte's high bits say how many bytes follow.
    uint64_t number() {
        const uint8_t first = byte();
        uint8_t mask = 0x80;
        uint64_t value = 0;
        for (int i = 0; i < 8; ++i) {
            if (!(first & mask)) {
                const uint64_t high = first & (mask - 1u);
                return value | (high << (8 * i));
            }
            value |= static_cast<uint64_t>(byte()) << (8 * i);
            mask >>= 1;
        }
        return value;
    }
    uint64_t count() {
        const uint64_t n = number();
        if (n > kMaxCount) ok_ = false;
        return ok_ ? n : 0;
    }
    void skip(uint64_t n) {
        if (n > static_cast<uint64_t>(end_ - p_)) {
            ok_ = false;
            p_ = end_;
        } else {
            p_ += n;
        }
    }
    const uint8_t* here() const { return p_; }
    std::vector<bool> bits(size_t n) {
        std::vector<bool> v(n);
        uint8_t b = 0, mask = 0;
        for (size_t i = 0; i < n; ++i) {
            if (!mask) {
                b = byte();
                mask = 0x80;
            }
            v[i] = (b & mask) != 0;
            mask >>= 1;
        }
        return v;
    }
    // A bit vector that may say "all defined" first.
    std::vector<bool> definedBits(size_t n) {
        if (byte()) return std::vector<bool>(n, true);
        return bits(n);
    }
    void skipCrcs(size_t n) {
        const std::vector<bool> defined = definedBits(n);
        for (bool d : defined)
            if (d) u32();
    }

private:
    const uint8_t* p_;
    const uint8_t* end_;
    bool ok_ = true;
};

bool readPackInfo(Reader& r, SevenZip::StreamsInfo& s) {
    s.packPos = r.number();
    const uint64_t n = r.count();
    for (;;) {
        const uint8_t id = r.byte();
        if (!r.ok()) return false;
        if (id == kEnd) break;
        if (id == kSize) {
            s.packSizes.resize(n);
            for (auto& v : s.packSizes) v = r.number();
        } else if (id == kCrc) {
            r.skipCrcs(n);
        } else {
            r.skip(r.number());
        }
    }
    if (s.packSizes.size() != n) s.packSizes.resize(n, 0);
    return r.ok();
}

bool readFolder(Reader& r, SevenZip::Folder& f) {
    const uint64_t coders = r.count();
    if (!coders || coders > 64) return false;
    uint32_t totalIn = 0, totalOut = 0;
    for (uint64_t i = 0; i < coders; ++i) {
        const uint8_t flags = r.byte();
        SevenZip::Coder c;
        if (flags & 0x80) return false;  // alternative methods: never written
        c.id.resize(flags & 0x0F);
        for (auto& b : c.id) b = r.byte();
        if (flags & 0x10) {
            c.inStreams = static_cast<uint32_t>(r.count());
            c.outStreams = static_cast<uint32_t>(r.count());
        }
        if (flags & 0x20) {
            c.props.resize(static_cast<size_t>(r.count()));
            for (auto& b : c.props) b = r.byte();
        }
        totalIn += c.inStreams;
        totalOut += c.outStreams;
        f.coders.push_back(std::move(c));
    }
    if (!totalOut || totalOut > 64 || totalIn > 64) return false;
    for (uint32_t i = 0; i + 1 < totalOut; ++i) {
        const uint32_t in = static_cast<uint32_t>(r.number()), out = static_cast<uint32_t>(r.number());
        f.bindPairs.emplace_back(in, out);
    }
    if (totalIn < f.bindPairs.size()) return false;
    const uint32_t packed = totalIn - static_cast<uint32_t>(f.bindPairs.size());
    if (packed == 1) {
        for (uint32_t i = 0; i < totalIn; ++i)
            if (std::none_of(f.bindPairs.begin(), f.bindPairs.end(), [&](const auto& p) { return p.first == i; })) {
                f.packedStreams.push_back(i);
                break;
            }
    } else {
        for (uint32_t i = 0; i < packed; ++i) f.packedStreams.push_back(static_cast<uint32_t>(r.number()));
    }
    f.unpackSizes.resize(totalOut);
    return r.ok() && !f.packedStreams.empty();
}

bool readUnpackInfo(Reader& r, SevenZip::StreamsInfo& s) {
    if (r.byte() != kFolder) return false;
    const uint64_t n = r.count();
    if (r.byte() != 0) return false;  // folders kept elsewhere: never written
    s.folders.resize(n);
    uint32_t pack = 0;
    for (auto& f : s.folders) {
        if (!readFolder(r, f)) return false;
        f.firstPackStream = pack;
        pack += static_cast<uint32_t>(f.packedStreams.size());
    }
    if (r.byte() != kCodersUnpackSize) return false;
    for (auto& f : s.folders)
        for (auto& size : f.unpackSizes) size = r.number();
    for (;;) {
        const uint8_t id = r.byte();
        if (!r.ok()) return false;
        if (id == kEnd) break;
        if (id == kCrc) {
            s.folderCrcs = r.definedBits(static_cast<size_t>(n));
            for (bool d : s.folderCrcs)
                if (d) r.u32();
        } else {
            r.skip(r.number());
        }
    }
    return r.ok();
}

bool readSubStreamsInfo(Reader& r, SevenZip::StreamsInfo& s) {
    s.streamsPerFolder.assign(s.folders.size(), 1);
    uint8_t id = r.byte();
    if (id == kNumUnpackStream) {
        for (auto& n : s.streamsPerFolder) n = static_cast<uint32_t>(r.count());
        id = r.byte();
    }
    const bool sizes = id == kSize;
    for (size_t i = 0; i < s.folders.size(); ++i) {
        const uint32_t n = s.streamsPerFolder[i];
        if (!n) continue;
        uint64_t sum = 0;
        for (uint32_t k = 1; k < n; ++k) {
            const uint64_t v = sizes ? r.number() : 0;
            s.streamSizes.push_back(v);
            sum += v;
        }
        const uint64_t total = s.folders[i].unpackSize();
        if (sum > total) return false;
        s.streamSizes.push_back(total - sum);
    }
    if (sizes) id = r.byte();
    while (r.ok() && id != kEnd) {
        if (id == kCrc) {
            size_t unknown = 0;  // the streams whose CRC is not the folder's already
            for (size_t i = 0; i < s.folders.size(); ++i) {
                const bool folderCrc = i < s.folderCrcs.size() && s.folderCrcs[i];
                if (!(s.streamsPerFolder[i] == 1 && folderCrc)) unknown += s.streamsPerFolder[i];
            }
            r.skipCrcs(unknown);
        } else {
            r.skip(r.number());
        }
        id = r.byte();
    }
    return r.ok();
}

bool readStreamsInfo(Reader& r, SevenZip::StreamsInfo& s) {
    bool sub = false;
    for (;;) {
        const uint8_t id = r.byte();
        if (!r.ok()) return false;
        if (id == kEnd) break;
        if (id == kPackInfo) {
            if (!readPackInfo(r, s)) return false;
        } else if (id == kUnpackInfo) {
            if (!readUnpackInfo(r, s)) return false;
        } else if (id == kSubStreamsInfo) {
            if (!readSubStreamsInfo(r, s)) return false;
            sub = true;
        } else {
            return false;
        }
    }
    if (!sub) {
        s.streamsPerFolder.assign(s.folders.size(), 1);
        for (const auto& f : s.folders) s.streamSizes.push_back(f.unpackSize());
    }
    return true;
}

std::string utf8(const std::u16string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        uint32_t c = s[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + (s[++i] - 0xDC00);
        if (c < 0x80) {
            out += static_cast<char>(c);
        } else if (c < 0x800) {
            out += static_cast<char>(0xC0 | (c >> 6));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            out += static_cast<char>(0xE0 | (c >> 12));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (c >> 18));
            out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    for (char& c : out)
        if (c == '\\') c = '/';
    return out;
}

bool fail(std::string* error, const char* why) {
    if (error) *error = why;
    return false;
}

}  // namespace

bool lzmaDecode(const uint8_t* props, size_t propsSize, const uint8_t* in, size_t inSize, uint64_t size,
                std::vector<uint8_t>& out) {
    if (propsSize < 5 || size > (1ull << 31)) return false;
    auto lzma = std::make_unique<LzmaDecoder>();
    if (!lzma->setProps(props[0])) return false;
    lzma->resetState();
    RangeDecoder rc;
    if (!rc.init(in, inSize)) return false;
    out.clear();
    out.reserve(static_cast<size_t>(std::min<uint64_t>(size, 64u << 20)));
    return lzma->decode(rc, out, static_cast<size_t>(size), 0) && out.size() == size;
}

bool lzma2Decode(const uint8_t* in, size_t inSize, uint64_t size, std::vector<uint8_t>& out) {
    if (size > (1ull << 31)) return false;
    auto lzma = std::make_unique<LzmaDecoder>();
    out.clear();
    out.reserve(static_cast<size_t>(std::min<uint64_t>(size, 64u << 20)));
    size_t p = 0, dictStart = 0;
    bool haveProps = false;
    while (p < inSize) {
        const uint8_t control = in[p++];
        if (control == 0x00) return out.size() == size;
        if (control == 0x01 || control == 0x02) {  // stored, with the dictionary reset or not
            if (p + 2 > inSize) return false;
            const size_t n = ((static_cast<size_t>(in[p]) << 8) | in[p + 1]) + 1;
            p += 2;
            if (p + n > inSize) return false;
            if (control == 0x01) dictStart = out.size();
            out.insert(out.end(), in + p, in + p + n);
            p += n;
            continue;
        }
        if (control < 0x80 || p + 4 > inSize) return false;
        const size_t unpacked = ((static_cast<size_t>(control & 0x1F) << 16) | (static_cast<size_t>(in[p]) << 8) | in[p + 1]) + 1;
        const size_t packed = ((static_cast<size_t>(in[p + 2]) << 8) | in[p + 3]) + 1;
        p += 4;
        const int reset = (control >> 5) & 3;
        if (reset == 3) dictStart = out.size();
        if (reset >= 2) {
            if (p >= inSize || !lzma->setProps(in[p++])) return false;
            haveProps = true;
        }
        if (!haveProps) return false;
        if (reset >= 1) lzma->resetState();
        if (p + packed > inSize) return false;
        RangeDecoder rc;
        if (!rc.init(in + p, packed)) return false;
        if (!lzma->decode(rc, out, out.size() + unpacked, dictStart)) return false;
        p += packed;
    }
    return out.size() == size;
}

uint64_t SevenZip::Folder::unpackSize() const {
    // The out stream no bind pair takes: the folder's result.
    for (size_t i = unpackSizes.size(); i-- > 0;)
        if (std::none_of(bindPairs.begin(), bindPairs.end(), [&](const auto& p) { return p.second == i; }))
            return unpackSizes[i];
    return 0;
}

bool SevenZip::isSevenZip(const uint8_t* data, size_t size) {
    return size >= 32 && std::memcmp(data, kSignature, sizeof kSignature) == 0;
}

bool SevenZip::decodeFolder(const StreamsInfo& info, size_t index, std::vector<uint8_t>& out, std::string* error) {
    const Folder& f = info.folders[index];
    if (f.coders.size() != 1 || f.packedStreams.size() != 1 || f.coders[0].inStreams != 1 || f.coders[0].outStreams != 1)
        return fail(error, tr("el .7z usa un filtro que plumemu no lee (solo LZMA, LZMA2 o sin comprimir)"));
    // Where its packed stream is: after the archive's 32-byte start, at packPos, after the
    // packed streams before it.
    uint64_t at = 32 + info.packPos;
    for (uint32_t i = 0; i < f.firstPackStream && i < info.packSizes.size(); ++i) at += info.packSizes[i];
    if (f.firstPackStream >= info.packSizes.size()) return fail(error, tr("el .7z está dañado"));
    const uint64_t packSize = info.packSizes[f.firstPackStream];
    if (at > data_.size() || packSize > data_.size() - at) return fail(error, tr("el .7z está dañado"));
    const uint8_t* in = data_.data() + at;
    const Coder& c = f.coders[0];
    const uint64_t size = f.unpackSize();
    bool ok;
    if (c.id == std::vector<uint8_t>{0x00}) {
        if (size != packSize) return fail(error, tr("el .7z está dañado"));
        out.assign(in, in + packSize);
        ok = true;
    } else if (c.id == std::vector<uint8_t>{0x03, 0x01, 0x01}) {
        ok = lzmaDecode(c.props.data(), c.props.size(), in, static_cast<size_t>(packSize), size, out);
    } else if (c.id == std::vector<uint8_t>{0x21}) {
        ok = lzma2Decode(in, static_cast<size_t>(packSize), size, out);
    } else if (!c.id.empty() && c.id[0] == 0x06) {
        return fail(error, tr("el .7z está cifrado con contraseña"));
    } else {
        return fail(error, tr("el .7z usa un método que plumemu no lee (solo LZMA, LZMA2 o sin comprimir)"));
    }
    if (!ok) return fail(error, tr("el .7z está dañado"));
    return true;
}

bool SevenZip::open(std::vector<uint8_t> data, std::string* error) {
    data_ = std::move(data);
    streams_ = StreamsInfo{};
    entries_.clear();
    entryFolder_.clear();
    entryOffset_.clear();
    cachedFolder_ = -1;
    cached_.clear();
    if (!isSevenZip(data_.data(), data_.size())) return fail(error, tr("no es un .7z"));
    Reader start(data_.data() + 12, 20);
    const uint64_t offset = start.u64(), size = start.u64();
    const uint32_t crc = start.u32();
    if (offset > data_.size() - 32 || size > data_.size() - 32 - offset) return fail(error, tr("el .7z está dañado"));
    if (size == 0) return true;  // an empty archive
    const uint8_t* header = data_.data() + 32 + offset;
    if (static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, header, static_cast<size_t>(size))) != crc)
        return fail(error, tr("el .7z está dañado"));

    std::vector<uint8_t> unpacked(header, header + size);
    // A packed header: its streams say where the real one is, packed.
    for (int round = 0; round < 4 && !unpacked.empty() && unpacked[0] == kEncodedHeader; ++round) {
        Reader r(unpacked.data() + 1, unpacked.size() - 1);
        StreamsInfo info;
        if (!readStreamsInfo(r, info) || info.folders.empty()) return fail(error, tr("el .7z está dañado"));
        std::vector<uint8_t> next;
        if (!decodeFolder(info, 0, next, error)) return false;
        unpacked = std::move(next);
    }
    Reader r(unpacked.data(), unpacked.size());
    if (r.byte() != kHeader) return fail(error, tr("el .7z está dañado"));
    uint8_t id = r.byte();
    if (id == kArchiveProperties) {
        for (;;) {
            const uint8_t type = r.byte();
            if (!r.ok() || type == kEnd) break;
            r.skip(r.number());
        }
        id = r.byte();
    }
    if (id == kAdditionalStreamsInfo) {
        StreamsInfo ignored;
        if (!readStreamsInfo(r, ignored)) return fail(error, tr("el .7z está dañado"));
        id = r.byte();
    }
    if (id == kMainStreamsInfo) {
        if (!readStreamsInfo(r, streams_)) return fail(error, tr("el .7z está dañado"));
        id = r.byte();
    }
    std::vector<bool> emptyStream, emptyFile;
    if (id == kFilesInfo) {
        const uint64_t files = r.count();
        entries_.resize(files);
        for (;;) {
            const uint8_t type = r.byte();
            if (!r.ok()) return fail(error, tr("el .7z está dañado"));
            if (type == kEnd) break;
            const uint64_t propSize = r.number();
            const uint8_t* propEnd = r.here() + propSize;
            if (type == kName) {
                if (r.byte() != 0) return fail(error, tr("el .7z está dañado"));
                for (auto& e : entries_) {
                    std::u16string name;
                    for (;;) {
                        const uint16_t lo = r.byte(), hi = r.byte();
                        const char16_t c = static_cast<char16_t>(lo | (hi << 8));
                        if (!r.ok() || c == 0) break;
                        name += c;
                    }
                    e.name = utf8(name);
                }
            } else if (type == kEmptyStream) {
                emptyStream = r.bits(files);
                emptyFile.assign(files, false);
            } else if (type == kEmptyFile) {
                size_t empties = 0;
                for (bool b : emptyStream) empties += b;
                emptyFile = r.bits(empties);
            }
            // Every property ends where its size says (the rest are times, attributes...).
            if (r.here() > propEnd) return fail(error, tr("el .7z está dañado"));
            r.skip(static_cast<uint64_t>(propEnd - r.here()));
        }
    }
    if (!r.ok()) return fail(error, tr("el .7z está dañado"));

    // Each file with data takes the next stream, folder by folder.
    size_t folder = 0, inFolder = 0, stream = 0, empty = 0;
    uint64_t offsetInFolder = 0;
    entryFolder_.assign(entries_.size(), -1);
    entryOffset_.assign(entries_.size(), 0);
    for (size_t i = 0; i < entries_.size(); ++i) {
        Entry& e = entries_[i];
        const bool noStream = i < emptyStream.size() && emptyStream[i];
        if (noStream) {
            const bool isFile = empty < emptyFile.size() && emptyFile[empty];
            ++empty;
            e.directory = !isFile;
            e.size = 0;
            continue;
        }
        while (folder < streams_.folders.size() && inFolder >= streams_.streamsPerFolder[folder]) {
            ++folder;
            inFolder = 0;
            offsetInFolder = 0;
        }
        if (folder >= streams_.folders.size() || stream >= streams_.streamSizes.size()) return fail(error, tr("el .7z está dañado"));
        e.size = streams_.streamSizes[stream];
        entryFolder_[i] = static_cast<int64_t>(folder);
        entryOffset_[i] = offsetInFolder;
        offsetInFolder += e.size;
        ++stream;
        ++inFolder;
    }
    return true;
}

bool SevenZip::extract(size_t index, std::vector<uint8_t>& out, std::string* error) {
    if (index >= entries_.size()) return fail(error, tr("el .7z está dañado"));
    const int64_t folder = entryFolder_[index];
    if (folder < 0) {
        out.clear();
        return true;
    }
    if (folder != cachedFolder_) {
        cachedFolder_ = -1;
        if (!decodeFolder(streams_, static_cast<size_t>(folder), cached_, error)) return false;
        cachedFolder_ = folder;
    }
    const uint64_t at = entryOffset_[index], size = entries_[index].size;
    if (at > cached_.size() || size > cached_.size() - at) return fail(error, tr("el .7z está dañado"));
    out.assign(cached_.begin() + static_cast<std::ptrdiff_t>(at), cached_.begin() + static_cast<std::ptrdiff_t>(at + size));
    return true;
}

}  // namespace plum
