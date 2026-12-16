#include "game_file.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>

#include "cmc.h"
#include "core/i18n.h"
#include "miniz.h"

namespace plumneo {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// A zip read from its file as needed (its directory, then each file asked for), not all
// at once: Neo Geo sets are tens of megabytes.
class Zip {
public:
    explicit Zip(const std::string& path) : in_(fs::u8path(path), std::ios::binary) {
        if (!in_) return;
        in_.seekg(0, std::ios::end);
        const auto size = static_cast<uint64_t>(in_.tellg());
        zip_.m_pRead = [](void* opaque, mz_uint64 offset, void* buf, size_t n) -> size_t {
            auto* self = static_cast<Zip*>(opaque);
            self->in_.clear();
            self->in_.seekg(static_cast<std::streamoff>(offset));
            self->in_.read(static_cast<char*>(buf), static_cast<std::streamsize>(n));
            return static_cast<size_t>(self->in_.gcount());
        };
        zip_.m_pIO_opaque = this;
        open_ = size > 0 && mz_zip_reader_init(&zip_, size, 0);
    }
    ~Zip() {
        if (open_) mz_zip_reader_end(&zip_);
    }
    Zip(const Zip&) = delete;
    Zip& operator=(const Zip&) = delete;
    bool ok() const { return open_; }
    std::vector<std::string> names() {
        std::vector<std::string> out;
        if (!open_) return out;
        for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip_); ++i) {
            mz_zip_archive_file_stat st;
            if (mz_zip_reader_file_stat(&zip_, i, &st) && !st.m_is_directory) out.push_back(st.m_filename);
        }
        return out;
    }
    bool read(const std::string& name, std::vector<uint8_t>& out) {
        if (!open_) return false;
        const int index = mz_zip_reader_locate_file(&zip_, name.c_str(), nullptr, 0);
        if (index < 0) return false;
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip_, static_cast<mz_uint>(index), &st)) return false;
        out.resize(static_cast<size_t>(st.m_uncomp_size));
        return mz_zip_reader_extract_to_mem(&zip_, static_cast<mz_uint>(index), out.data(), out.size(), 0) != 0;
    }

private:
    std::ifstream in_;
    mz_zip_archive zip_{};
    bool open_ = false;
};

// What a chip of a set is, by its file's name: MAME calls them "201-p1.p1", "242-p2.sp2",
// "201-v1.v1", "001-v21.v21", "201-c3.c3" (the kind and number in the extension), and some
// dumps "201-p1.bin" (in the name). Kind 0 when it is none.
struct Chip {
    char kind = 0;  // 'p', 's', 'm', 'v' or 'c'
    int number = 0;
};

Chip chipOf(const std::string& path) {
    std::string name = lower(path);
    const size_t slash = name.find_last_of("/\\");
    if (slash != std::string::npos) name = name.substr(slash + 1);
    // A tag: the kind's letters, its number (one or two digits) and, in some dumps, a few
    // letters or digits more that say which version it is (p1h, c1p, p1cr2, m1_decrypted).
    auto parse = [](const std::string& tag) -> Chip {
        size_t letters = 0;
        while (letters < tag.size() && std::isalpha(static_cast<unsigned char>(tag[letters]))) ++letters;
        size_t digits = letters;
        while (digits < tag.size() && digits - letters < 2 && std::isdigit(static_cast<unsigned char>(tag[digits]))) ++digits;
        if (letters == 0 || digits == letters) return {};
        const std::string rest = tag.substr(digits);
        if (rest.size() > 4 || (!rest.empty() && !std::isalpha(static_cast<unsigned char>(rest[0])))) return {};
        for (char ch : rest)
            if (!std::isalnum(static_cast<unsigned char>(ch))) return {};
        const std::string kind = tag.substr(0, letters);
        const int number = std::stoi(tag.substr(letters, digits - letters));
        if (number <= 0) return {};
        static const struct {
            const char* letters;
            char kind;
        } kKinds[] = {{"p", 'p'},  {"sp", 'p'}, {"ep", 'p'}, {"pg", 'p'}, {"hp", 'p'}, {"ph", 'p'}, {"pn", 'p'},
                      {"s", 's'},  {"sg", 's'}, {"m", 'm'},  {"mg", 'm'}, {"v", 'v'},  {"c", 'c'}};
        for (const auto& k : kKinds)
            if (kind == k.letters) return {k.kind, number};
        return {};
    };
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos) return {};
    if (const Chip c = parse(name.substr(dot + 1)); c.kind) return c;
    // "201-p1.bin", "kf2k1_c1.rom", "262-c1-08-e0.bin", "265-262_decrypted-m1.bin": the
    // tag is one of the name's parts, between '-' and '_' (the last that is one).
    const std::string stem = name.substr(0, dot);
    Chip found;
    size_t from = 0;
    while (from <= stem.size()) {
        size_t to = stem.find_first_of("-_", from);
        if (to == std::string::npos) to = stem.size();
        if (from > 0 || to < stem.size())  // a name without parts ("neogeo.rom") is no chip
            if (const Chip c = parse(stem.substr(from, to - from)); c.kind) found = c;
        from = to + 1;
    }
    return found;
}

bool hasHeader(const std::vector<uint8_t>& p, size_t at) {
    static const char kMark[] = "NEO-GEO";
    return p.size() >= at + 7 && std::memcmp(p.data() + at, kMark, 7) == 0;
}

void swapBytes(std::vector<uint8_t>& d) {
    for (size_t i = 0; i + 1 < d.size(); i += 2) std::swap(d[i], d[i + 1]);
}

// The chips of a set, by kind and number.
using Chips = std::map<std::pair<char, int>, std::vector<uint8_t>>;

bool readChips(const std::string& path, Chips& chips) {
    Zip zip(path);
    if (!zip.ok()) return false;
    for (const std::string& name : zip.names()) {
        // The NEO-SMA's own ROM ("ka.neo-sma"), what the encrypted program needs beside it.
        const std::string low = lower(name);
        if (low.find("sma") != std::string::npos && !chips.count({'a', 1})) {
            std::vector<uint8_t> data;
            if (zip.read(name, data) && !data.empty()) chips[{'a', 1}] = std::move(data);
            continue;
        }
        const Chip c = chipOf(name);
        if (!c.kind || chips.count({c.kind, c.number})) continue;
        std::vector<uint8_t> data;
        if (zip.read(name, data) && !data.empty()) chips[{c.kind, c.number}] = std::move(data);
    }
    return true;
}

bool hasKind(const Chips& chips, char kind) {
    for (const auto& c : chips)
        if (c.first.first == kind) return true;
    return false;
}

// TerraOnion's NeoSD .neo: a header of 4096 bytes ("NEO" and version 1, then the sizes
// of P, S, M, V1, V2 and C, little-endian, the year, genre, screenshot, NGH, the name and
// the maker), then those six regions one after another as MAME's loaders leave them (C
// with C1's and C2's bytes interleaved; V2, when there is one, ADPCM-B's).
constexpr size_t kNeoHeader = 4096;

bool isNeoPath(const std::string& path) { return lower(fs::u8path(path).extension().u8string()) == ".neo"; }

uint32_t le32(const uint8_t* p) { return static_cast<uint32_t>(p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24); }

// The sizes from a .neo's header, false if it is not one (or its regions do not fit in it).
bool neoSizes(const std::string& path, uint32_t sizes[6]) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    uint8_t h[28];
    if (!in.read(reinterpret_cast<char*>(h), sizeof h) || std::memcmp(h, "NEO\x01", 4) != 0) return false;
    in.seekg(0, std::ios::end);
    const uint64_t size = static_cast<uint64_t>(in.tellg());
    uint64_t total = kNeoHeader;
    for (int i = 0; i < 6; ++i) total += sizes[i] = le32(h + 4 + i * 4);
    return sizes[0] > 0 && total <= size;
}

bool readNeo(const std::string& path, Chips& chips) {
    uint32_t sizes[6];
    if (!neoSizes(path, sizes)) return false;
    std::ifstream in(fs::u8path(path), std::ios::binary);
    in.seekg(kNeoHeader);
    std::vector<uint8_t> region[6];
    for (int i = 0; i < 6; ++i) {
        region[i].resize(sizes[i]);
        if (sizes[i] && !in.read(reinterpret_cast<char*>(region[i].data()), sizes[i])) return false;
    }
    chips[{'p', 1}] = std::move(region[0]);
    if (!region[1].empty()) chips[{'s', 1}] = std::move(region[1]);
    if (!region[2].empty()) chips[{'m', 1}] = std::move(region[2]);
    if (!region[3].empty()) chips[{'v', 1}] = std::move(region[3]);
    if (!region[4].empty()) chips[{'v', 21}] = std::move(region[4]);  // ADPCM-B's own
    if (!region[5].empty()) {  // back to C1 (the even bytes) and C2, which readRomSet interleaves
        std::vector<uint8_t> c1(region[5].size() / 2), c2(region[5].size() / 2);
        for (size_t i = 0; i < c1.size(); ++i) {
            c1[i] = region[5][i * 2];
            c2[i] = region[5][i * 2 + 1];
        }
        chips[{'c', 1}] = std::move(c1);
        chips[{'c', 2}] = std::move(c2);
    }
    return true;
}

std::vector<std::string> zipNamesOf(const std::string& path) {
    if (lower(fs::u8path(path).extension().u8string()) != ".zip") return {};
    Zip zip(path);
    return zip.names();
}

// The clones whose names do not begin with their parent's, as MAME (and FinalBurn Neo,
// for the "nd"/"n" sets, the decrypted ones) has them.
constexpr const char* kParents[][2] = {
    {"bngbeadn", "bangbead"}, {"burningh", "burningf"}, {"ct2k3sa", "cthd2003"},  {"ct2k3sp", "cthd2003"},
    {"cthd2003", "kof2001"},  {"fatfursa", "fatfursp"}, {"fightfva", "fightfev"}, {"fswords", "samsho3"},
    {"garoubl", "garou"},     {"garouo", "garou"},      {"garoup", "garou"},      {"gpilotsh", "gpilots"},
    {"kf10thep", "kof10th"},  {"kf2k2mp", "kof2002"},   {"kf2k2mp2", "kof2002"},  {"kf2k2pla", "kof2002"},
    {"kf2k2pls", "kof2002"},  {"kf2k3bl", "kof2003"},   {"kf2k3bla", "kof2003"},  {"kf2k3pl", "kof2003"},
    {"kf2k3upl", "kof2003"},  {"kf2k5uni", "kof10th"},  {"kof2002b", "kof2002"},  {"kof2k1nd", "kof2001"},
    {"kof2k2nd", "kof2002"},  {"kof2k3nd", "kof2003"},  {"kof2k4se", "kof2002"},  {"kof2knd", "kof2000"},
    {"kof97pls", "kof97"},    {"kofse2k4", "kof2002"},  {"kog", "kof97"},         {"lans2004", "shocktr2"},
    {"lastbldh", "lastblad"}, {"lastsold", "lastblad"}, {"matrimbl", "matrim"},   {"matrimnd", "matrim"},
    {"ms4plus", "mslug4"},    {"ms5plus", "mslug5"},    {"mslug3b6", "mslug3"},   {"mslug3nd", "mslug3"},
    {"nitdbl", "nitd"},       {"pbobblna", "pbobblen"}, {"preisl2n", "preisle2"}, {"puzzldpr", "puzzledp"},
    {"rotdnd", "rotd"},       {"samsh5nd", "samsho5"},  {"samsh5sh", "samsh5sp"}, {"samsh5sn", "samsh5sp"},
    {"samsho5b", "samsho5"},  {"sengokh", "sengoku"},   {"shocktra", "shocktro"}, {"sngoku3n", "sengoku3"},
    {"socbrala", "socbrawl"}, {"ss5shnd", "samsh5sp"},  {"svcboot", "svc"},       {"svcnd", "svc"},
    {"svcplus", "svc"},       {"svcplusa", "svc"},      {"svcsplus", "svc"},      {"tophunta", "tophuntr"},
    {"zintrkcd", "zintrckb"},
};

// A clone's parent: the one MAME names (kParents) if it is in the same folder, or else
// the set there whose name begins the clone's, the longest such ("kof98" for kof98a);
// empty if there is none.
std::string parentSet(const std::string& path) {
    std::error_code ec;
    const fs::path file = fs::absolute(fs::u8path(path), ec);
    const std::string name = lower(file.stem().u8string());
    for (const auto& pair : kParents)
        if (name == pair[0]) {
            for (const char* ext : {".zip", ".ZIP"}) {
                const fs::path parent = file.parent_path() / (std::string(pair[1]) + ext);
                if (fs::is_regular_file(parent, ec)) return parent.u8string();
            }
            break;
        }
    std::string best;
    size_t bestSize = 0;
    for (const auto& entry : fs::directory_iterator(file.parent_path(), ec)) {
        const std::string stem = lower(entry.path().stem().u8string());
        if (lower(entry.path().extension().u8string()) != ".zip" || stem.size() >= name.size() || stem.size() < 3) continue;
        if (name.compare(0, stem.size(), stem) == 0 && stem.size() > bestSize && stem != "neogeo") {
            best = entry.path().u8string();
            bestSize = stem.size();
        }
    }
    return best;
}

// The kinds of chip a zip has (and its parents', up to two above it).
struct Kinds {
    bool p = false, c = false, m = false, s = false, v = false;
};

Kinds kindsOf(const std::string& path, int depth = 0) {
    Kinds k;
    for (const std::string& name : zipNamesOf(path)) {
        switch (chipOf(name).kind) {
            case 'p': k.p = true; break;
            case 'c': k.c = true; break;
            case 'm': k.m = true; break;
            case 's': k.s = true; break;
            case 'v': k.v = true; break;
            default: break;
        }
    }
    if (depth < 2 && !(k.p && k.c && k.m)) {
        const std::string parent = parentSet(path);
        if (!parent.empty()) {
            const Kinds up = kindsOf(parent, depth + 1);
            k.p |= up.p;
            k.c |= up.c;
            k.m |= up.m;
            k.s |= up.s;
            k.v |= up.v;
        }
    }
    return k;
}

}  // namespace

bool isGameFile(const std::string& path) {
    if (isNeoPath(path)) {
        uint32_t sizes[6];
        return neoSizes(path, sizes) && sizes[2] && sizes[5];  // its program, sound and graphics
    }
    if (!isSetFile(path)) return false;
    // A clone may have only some of its chips: it is a game with its parent's.
    const Kinds k = kindsOf(path);
    return k.p && k.c && k.m;
}

bool isSetFile(const std::string& path) {
    if (isNeoPath(path)) {
        uint32_t sizes[6];
        return neoSizes(path, sizes);
    }
    // A set MAME knows by its name, whatever its files are called (kf2k2mp2's "k2k2m2p1.bin").
    if (lower(fs::u8path(path).extension().u8string()) == ".zip") {
        const std::string name = lower(fs::u8path(path).stem().u8string());
        for (const auto& pair : kParents)
            if (name == pair[0]) return true;
    }
    // Every file in it a chip of a set's (or a protection chip's, "253-sma.kf"), and one at
    // least a program's or graphics' or sound's.
    bool any = false;
    for (const std::string& n : zipNamesOf(path)) {
        const std::string name = lower(n);
        if (chipOf(name).kind) {
            any = true;
            continue;
        }
        const size_t slash = name.find_last_of("/\\");
        const std::string base = slash == std::string::npos ? name : name.substr(slash + 1);
        if (base.find("sma") != std::string::npos || base.find("bios") != std::string::npos || base == "000-lo.lo" ||
            base == "sfix.sfix")
            continue;
        return false;
    }
    return any;
}

bool isBiosFile(const std::string& path) {
    bool sfix = false, lo = false;
    for (const std::string& n : zipNamesOf(path)) {
        const std::string name = lower(n);
        if (name.rfind("sfix", 0) == 0) sfix = true;
        if (name == "000-lo.lo" || name.rfind("000-lo", 0) == 0) lo = true;
    }
    return sfix && lo;
}

bool readRomSet(const std::string& path, RomSet& set, std::string* error) {
    Chips chips;
    const bool neo = isNeoPath(path);
    if (neo ? !readNeo(path, chips) : !readChips(path, chips)) {
        if (error) *error = neo ? plum::tr("no se pudo leer el .neo") : plum::tr("no se pudo leer el .zip");
        return false;
    }
    const fs::path file = fs::u8path(path);
    set.name = lower(file.stem().u8string());
    // A clone's zip has only the chips it changes: the rest are its parent's, a set in the
    // same folder whose name begins its own (kof98a, kof98).
    // By kind, but for the P ROMs: a clone whose own are smaller than its parent's takes
    // those it lacks (sengokh: its P1, the parent's P2). And the parent's parent, for a
    // hack of a clone (ct2k3sp, cthd2003, kof2001).
    std::string from = path;
    for (int depth = 0; depth < 2 && !neo; ++depth) {  // a .neo has all its own
        if (hasKind(chips, 'p') && hasKind(chips, 'c') && hasKind(chips, 'm') && hasKind(chips, 'v') && hasKind(chips, 's'))
            break;
        from = parentSet(from);
        if (from.empty()) break;
        Chips parent;
        readChips(from, parent);
        auto sizeOfP = [](const Chips& from) {
            size_t n = 0;
            for (const auto& c : from)
                if (c.first.first == 'p') n += c.second.size();
            return n;
        };
        const bool fewerP = hasKind(chips, 'p') && sizeOfP(chips) < sizeOfP(parent);
        const Chips own = chips;
        for (auto& c : parent)
            if (!hasKind(own, c.first.first) || (fewerP && c.first.first == 'p' && !own.count(c.first)))
                chips.insert(std::move(c));
    }
    if (!hasKind(chips, 'p')) {
        if (error) *error = plum::tr("el .zip no tiene el programa de un juego de Neo Geo (P ROM)");
        return false;
    }
    set.p.clear();
    set.s.clear();
    set.m.clear();
    set.vA.clear();
    set.vB.clear();
    set.c.clear();
    // P: the first chip, then the rest one after another. Its bytes are as the 68000 reads
    // them; a 2 MB P1 holds its second megabyte (the fixed one) first.
    // MAME's dumps keep the words little-endian (ROM_LOAD16_WORD_SWAP): the header, "NEO-GEO",
    // reads "EN-OEG". Whether the P ROMs are swapped is told by the first one's header, at
    // 0x100 or, in a 2 MB P1, 1 MB further on.
    bool firstP = true, swap = false;
    // The later cartridges whose program is encrypted too, as MAME's sets have it: decrypted
    // as their chips do.
    bool decrypted = false;
    if (!neo) {
        std::vector<std::vector<uint8_t>> pChips;
        for (const auto& [key, data] : chips)
            if (key.first == 'p') pChips.push_back(data);
        const auto sma = chips.find({'a', 1});
        decrypted = cmc::decryptProgram(set.name, pChips, sma != chips.end() ? &sma->second : nullptr, set.p);
    }
    auto headerOf = [](const std::vector<uint8_t>& d) {
        return hasHeader(d, 0x100) || (d.size() > 0x100000 && hasHeader(d, d.size() / 2 + 0x100));
    };
    for (auto& [key, data] : chips) {
        if (key.first != 'p' || decrypted) continue;
        if (firstP) {
            if (!headerOf(data)) {
                std::vector<uint8_t> swapped = data;
                swapBytes(swapped);
                if (headerOf(swapped)) {
                    data = std::move(swapped);
                    swap = true;
                }
            }
            if (!hasHeader(data, 0x100) && data.size() > 0x100000 && hasHeader(data, data.size() / 2 + 0x100))
                std::rotate(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(data.size() / 2), data.end());
            if (!hasHeader(data, 0x100)) {
                if (error) *error = plum::tr("el programa del juego está cifrado o no es de Neo Geo: este juego todavía no se puede jugar");
                return false;
            }
            firstP = false;
        } else if (swap) {
            swapBytes(data);
        }
        set.p.insert(set.p.end(), data.begin(), data.end());
    }
    for (auto& [key, data] : chips) {
        if (key.first == 's' && set.s.empty()) set.s = data;
        if (key.first == 'm' && set.m.empty()) set.m = data;
        if (key.first == 'v') {
            // v1, v2... feed both ADPCMs; v11, v12... ADPCM-A and v21, v22... ADPCM-B.
            std::vector<uint8_t>& to = key.second >= 20 ? set.vB : set.vA;
            to.insert(to.end(), data.begin(), data.end());
        }
    }
    // C: chips 1 and 2 make the first pair, the odd one the even bytes; then 3 and 4...
    // Each pair has its own place, as big as the largest pair: a smaller one leaves a gap
    // after it, where the cartridge has nothing (World Heroes Perfect's 4 MB pairs after an
    // 8 MB one, at 8, 16 and 24 MB, as MAME loads them; the same in King of Fighters '95,
    // Kizuna Encounter and Metal Slug 5's bootleg). Packed together, the tiles of the later
    // pairs would be read from the wrong place, and parts of a stage would come out empty.
    int lastC = 0;
    size_t slot = 0;
    for (const auto& c : chips)
        if (c.first.first == 'c') {
            lastC = std::max(lastC, c.first.second);
            slot = std::max(slot, c.second.size() * 2);
        }
    size_t place = 0;
    for (int pair = 1; pair <= lastC; pair += 2) {
        auto a = chips.find({'c', pair}), b = chips.find({'c', pair + 1});
        if (a == chips.end() && b == chips.end()) continue;
        const size_t n = std::max(a != chips.end() ? a->second.size() : 0, b != chips.end() ? b->second.size() : 0);
        const size_t base = place;
        place += slot;
        set.c.resize(base + n * 2, 0);
        for (size_t i = 0; i < n; ++i) {
            if (a != chips.end() && i < a->second.size()) set.c[base + i * 2] = a->second[i];
            if (b != chips.end() && i < b->second.size()) set.c[base + i * 2 + 1] = b->second[i];
        }
    }
    if (set.m.empty()) {
        if (error) *error = plum::tr("el .zip no tiene el programa de sonido (M ROM)");
        return false;
    }
    if (set.c.empty()) {
        if (error) *error = plum::tr("el .zip no tiene los gráficos (C ROM)");
        return false;
    }
    if (set.s.empty()) {
        // The later cartridges keep the fix layer at the end of their encrypted C ROMs: those
        // MAME knows are decrypted as their chips do.
        const std::string parent = neo ? std::string() : parentSet(path);
        const std::string parentName = parent.empty() ? std::string() : lower(fs::u8path(parent).stem().u8string());
        if (!cmc::decryptSet(set, parentName)) {
            if (error) *error = plum::tr("los gráficos del juego están cifrados: este juego todavía no se puede jugar");
            return false;
        }
    }
    uint32_t crc = static_cast<uint32_t>(mz_crc32(MZ_CRC32_INIT, set.p.data(), set.p.size()));
    crc = static_cast<uint32_t>(mz_crc32(crc, set.m.data(), set.m.size()));
    crc = static_cast<uint32_t>(mz_crc32(crc, set.s.data(), set.s.size()));
    set.crc = crc;
    return true;
}

bool readBios(const std::string& path, BiosKind kind, Bios& bios, std::string* error) {
    Zip zip(path);
    if (!zip.ok()) {
        if (error) *error = plum::tr("no se pudo leer la BIOS de Neo Geo (neogeo.zip)");
        return false;
    }
    const std::vector<std::string> names = zip.names();
    auto find = [&](const char* const* list, size_t n) -> std::string {
        for (size_t i = 0; i < n; ++i)
            for (const std::string& name : names)
                if (lower(name) == list[i]) return name;
        return {};
    };
    static const char* const kAes[] = {"neo-epo.bin", "neo-po.bin", "neodebug.bin"};
    static const char* const kMvs[] = {"sp-s2.sp1", "sp-s.sp1", "sp-s3.sp1", "sp-u2.sp1", "sp-e.sp1", "sp1-u2",
                                       "sp1-u4.bin", "sp1-u3.bin", "asia-s3.rom", "vs-bios.rom", "sp-j2.sp1", "sp1.jipan.1024",
                                       "sp-45.sp1", "japan-j3.bin", "sp-1v1_3db8c.bin"};
    auto unibios = [&]() -> std::string {
        std::string best;
        for (const std::string& name : names)
            if (lower(name).rfind("uni-bios", 0) == 0 && lower(name) > lower(best)) best = name;
        return best;
    };
    std::string aes = find(kAes, std::size(kAes)), mvs = find(kMvs, std::size(kMvs)), uni = unibios();
    std::string chosen;
    bool isMvs = false;
    switch (kind) {
        case BiosKind::Aes: chosen = !aes.empty() ? aes : !mvs.empty() ? mvs : uni; break;
        case BiosKind::Mvs: chosen = !mvs.empty() ? mvs : !aes.empty() ? aes : uni; break;
        case BiosKind::Unibios: chosen = !uni.empty() ? uni : !aes.empty() ? aes : mvs; break;
    }
    if (chosen.empty() || !zip.read(chosen, bios.rom) || bios.rom.size() < 0x10000) {
        if (error) *error = plum::tr("el .zip no tiene ninguna BIOS de Neo Geo (neo-epo.bin, sp-s2.sp1, uni-bios...)");
        return false;
    }
    // The Universe BIOS runs on an arcade board (its backup RAM, its coins), as MAME's does.
    isMvs = chosen == mvs || chosen == uni;
    // The 68000's first long word is its stack, 0x0010F300: a BIOS dumped the other way round is turned.
    if (bios.rom[0] == 0x10 && bios.rom[1] == 0x00) swapBytes(bios.rom);
    bios.romName = chosen;
    bios.mvs = isMvs;
    static const char* const kSfix[] = {"sfix.sfix", "sfix.sfx", "sfix.bin", "sm1.sfix"};
    static const char* const kSm1[] = {"sm1.sm1"};
    static const char* const kLo[] = {"000-lo.lo", "lo.lo", "000-lo.bin"};
    const std::string sfix = find(kSfix, std::size(kSfix)), sm1 = find(kSm1, std::size(kSm1)), lo = find(kLo, std::size(kLo));
    bios.sfix.clear();
    bios.sm1.clear();
    bios.lo.clear();
    if (!sfix.empty()) zip.read(sfix, bios.sfix);
    if (!sm1.empty()) zip.read(sm1, bios.sm1);
    if (lo.empty() || !zip.read(lo, bios.lo) || bios.lo.size() < 0x10000) {
        if (error) *error = plum::tr("a la BIOS de Neo Geo le falta la ROM L0 (000-lo.lo)");
        return false;
    }
    return true;
}

std::string findBiosBeside(const std::string& gamePath) {
    std::error_code ec;
    // A bare name ("mslug.zip") is in the current folder.
    fs::path dir = fs::absolute(fs::u8path(gamePath), ec).parent_path();
    for (int up = 0; up < 2 && !dir.empty(); ++up, dir = dir.parent_path()) {
        for (const char* name : {"neogeo.zip", "NEOGEO.ZIP", "NeoGeo.zip"}) {
            const fs::path p = dir / name;
            if (fs::is_regular_file(p, ec)) return p.u8string();
        }
        for (const char* sub : {"bios", "BIOS"}) {
            const fs::path p = dir / sub / "neogeo.zip";
            if (fs::is_regular_file(p, ec)) return p.u8string();
        }
    }
    return {};
}

}  // namespace plumneo
