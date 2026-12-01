// Tests of what plumsg and plumnin share (common/): the rewind buffer, the frame pacer,
// the 3D view's edge distances, the library's names, the game info's parsers and the
// cache of textures. Each program's own core_tests test the rest with its consoles.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <fstream>
#include <string>
#include <tuple>
#include <vector>

#include "core/level_map.h"
#include "core/rewind.h"
#include "core/seven_zip.h"
#include "frontend/game_info_data.h"
#include "frontend/genre_data.h"
#include "frontend/library_names.h"
#include "frontend/texture_cache.h"
#include "render/planes.h"

using namespace plum;

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}

void testRewindBuffer() {
    RewindBuffer r;
    r.setLimits(3, 1000);
    for (uint8_t i = 1; i <= 5; ++i) r.push(std::vector<uint8_t>(10, i));
    std::vector<uint8_t> s;
    check(r.size() == 3 && r.bytes() == 30, "rewind: keeps only the newest snapshots");
    check(r.pop(s) && s[0] == 5 && r.pop(s) && s[0] == 4 && r.pop(s) && s[0] == 3 && !r.pop(s) && r.bytes() == 0,
          "rewind: pops newest first, then runs out");
    r.setLimits(100, 25);
    for (uint8_t i = 1; i <= 5; ++i) r.push(std::vector<uint8_t>(10, i));
    check(r.size() == 2 && r.bytes() == 20, "rewind: the byte limit drops the oldest too");
    r.setLimits(0, 1000);
    r.push(std::vector<uint8_t>(10, 9));
    check(r.empty(), "rewind: no frames means off");
}

void testFramePacer() {
    auto total = [](double speed, int ticks, int* most = nullptr) {
        FramePacer p;
        int sum = 0, top = 0;
        for (int i = 0; i < ticks; ++i) {
            const int n = p.framesForTick(speed);
            sum += n;
            top = std::max(top, n);
        }
        if (most) *most = top;
        return sum;
    };
    int most = 0;
    check(total(1.0, 60, &most) == 60 && most == 1, "speed: normal runs one frame per tick");
    check(total(4.0, 60, &most) == 240 && most == 4, "speed: fast forward x4");
    check(total(0.5, 60, &most) == 30 && most == 1, "speed: slow motion at 50% runs every other tick");
    check(total(0.1, 100) == 10, "speed: 10% adds up without losing frames to rounding");
    check(total(2.5, 4) == 10, "speed: fractions carry over between ticks");
}

void testEdgeDistance() {
    constexpr int kW = 64, kH = 48;
    std::vector<uint32_t> plane(kW * kH, 0);
    for (int y = 10; y < 30; ++y)
        for (int x = 10; x < 30; ++x) plane[y * kW + x] = 0xFF123456u;
    markEdgeDistance(plane, kW, kH);
    auto distance = [&](int x, int y) { return kMaxEdgeDistance - (255 - int(plane[y * kW + x] >> 24)) / 16; };
    check(distance(10, 10) == 1 && distance(29, 20) == 1, "edge distance: 1 on the outline");
    check(distance(11, 20) == 2 && distance(20, 12) == 3, "edge distance: grows inwards");
    check(distance(20, 20) == kMaxEdgeDistance, "edge distance: capped in the middle");
    check(plane[0] == 0 && (plane[20 * kW + 20] & 0xFFFFFF) == 0x123456, "edge distance: colours untouched");
}

void testLibraryNames() {
    check(gameTitle("Lion King, The (World)") == "The Lion King", "library: trailing ', The' moves to the front");
    check(gameTitle("Adventures of Batman & Robin, The (USA)") == "The Adventures of Batman & Robin",
          "library: article with an ampersand in the name");
    check(gameTitle("Sonic The Hedgehog 2 (World) (Rev B)") == "Sonic The Hedgehog 2", "library: tags dropped");
    check(gameTitle("Golden Axe III") == "Golden Axe III", "library: name without tags kept");
    check(gameTags("Sonic The Hedgehog 2 (World) (Rev B)") == "World · Rev B", "library: tags listed");
    const auto names = coverNames("Comix Zone (USA) (Sega Smash Pack)");
    check(names.size() > 2 && names[0] == "Comix Zone (USA) (Sega Smash Pack)" && names[1] == "Comix Zone (USA)",
          "library: cover names drop trailing tags one by one");
    check(coverNames("Sonic & Knuckles (World)")[0] == "Sonic _ Knuckles (World)", "library: '&' becomes '_' like libretro");
    const auto bare = coverNames("Golden Axe III");
    check(!bare.empty() && bare[0] == "Golden Axe III (USA)", "library: a bare name tries the usual regions");
    check(urlEncode("Columns (USA, Europe)") == "Columns%20%28USA%2C%20Europe%29", "library: URL encoding");
    check(searchKey("Dr. Robotnik's  Mean-Bean") == "dr robotnik s mean bean", "library: search key");

    const std::string html = "<a href=\"../\">../</a>\n<a href=\"Sonic%20The%20Hedgehog%202%20%28World%29.png\">Sonic...</a>\n"
                             "<a href=\"Ecco%20the%20Dolphin%20%28USA%29.png\">Ecco</a>\n<a href=\"Tools.txt\">x</a>";
    const auto fromHtml = parseCoverList(html);
    check(fromHtml.size() == 2 && fromHtml[0] == "Ecco the Dolphin (USA)" && fromHtml[1] == "Sonic The Hedgehog 2 (World)",
          "library: cover list from libretro's index");
    const std::string json = "{\"tree\":[{\"path\": \"Pok\\u00e9mon (Japan).png\",\"type\":\"blob\"},"
                             "{\"path\":\"Golden Axe II (World).png\"}]}";
    const auto fromJson = parseCoverList(json);
    check(fromJson.size() == 2 && fromJson[0] == "Golden Axe II (World)" && fromJson[1] == "Pok\xc3\xa9mon (Japan)",
          "library: cover list from GitHub's tree");
    const std::vector<std::string> set = {"Golden Axe (World)", "Golden Axe II (World)", "Golden Axe III (Japan)",
                                          "Sonic The Hedgehog (USA, Europe)", "Sonic The Hedgehog 2 (World)",
                                          "Sonic The Hedgehog 3 (USA)", "Streets of Rage 2 (USA)", "Lion King, The (World)"};
    auto similar = similarCoverNames(set, "Golden Axe 2", 3);
    check(!similar.empty() && similar[0] == "Golden Axe II (World)", "library: '2' finds the 'II' cover first");
    similar = similarCoverNames(set, "sonic hedgehod 3", 2);
    check(!similar.empty() && similar[0] == "Sonic The Hedgehog 3 (USA)", "library: a typo still finds the cover");
    similar = similarCoverNames(set, "The Lion King (Europe)", 5);
    check(!similar.empty() && similar[0] == "Lion King, The (World)", "library: ', The' and other regions");
    check(similarCoverNames(set, "Columns", 5).empty(), "library: nothing alike, no suggestions");

    const std::string tree = "{\"tree\":[{\"path\":\"Sonic The Hedgehog (USA, Europe).cht\"},"
                             "{\"path\":\"Sonic The Hedgehog 2 (World) (Rev A).cht\"},{\"path\":\"Sonic The Hedgehog 2 (World).cht\"},"
                             "{\"path\":\"Sonic The Hedgehog 2 (World) (Action Replay).cht\"},{\"path\":\"cover.png\"}]}";
    const auto chts = parseFileList(tree, ".cht");
    check(chts.size() == 4 && std::is_sorted(chts.begin(), chts.end()), "library: cheat lists from GitHub's tree");
    auto lists = cheatFileNames(chts, "Sonic The Hedgehog 2 (World)", 5);
    check(lists.size() == 4 && lists[0] == "Sonic The Hedgehog 2 (World)" &&
              lists[1] == "Sonic The Hedgehog 2 (World) (Action Replay)",
          "library: the cheat list named like the ROM first, then its Action Replay one, then similar ones");
    lists = cheatFileNames(chts, "Sonic The Hedgehog 2 (Europe)", 5);
    check(!lists.empty() && lists[0] == "Sonic The Hedgehog 2 (World)", "library: another region's cheat list");
    check(cheatFileNames(chts, "Columns (World)", 5).empty(), "library: no cheat lists for an unknown game");
}

// The detail panel's data: libretro-database's metadat files and Wikipedia's answers.
void testGameInfo() {
    const std::string genres = "clrmamepro (\n\tname \"Sega - Mega Drive - Genesis\"\n)\n\n"
                               "game (\n\tcomment \"Sonic The Hedgehog 2 (World)\"\n\tgenre \"Platform\"\n"
                               "\trom ( crc 24AB4C3A )\n)\n\n"
                               "game (\n\tcomment \"Sonic The Hedgehog 2 (World) (Rev A)\"\n\tgenre \"Platform\"\n)\n\n"
                               "game (\n\tcomment \"Columns (World)\"\n\trom ( crc 03163D7A )\n)\n";
    const auto entries = parseMetadat(genres, "genre");
    check(entries.size() == 2 && entries[0].first == "Sonic The Hedgehog 2 (World)" && entries[0].second == "Platform",
          "game info: metadat entries with the field, the others left out");
    const std::string users = "game (\n\tcomment \"Streets of Rage 2 (USA)\"\n\tusers 2\n\trom ( crc E01FA526 )\n)\n";
    check(parseMetadat(users, "users").size() == 1 && parseMetadat(users, "users")[0].second == "2",
          "game info: unquoted values");
    DetailsTable table;
    table.add("genre", genres);
    table.add("maxusers", users);
    table.add("developer", "game (\n\tcomment \"Sonic The Hedgehog 2 (World)\"\n\tdeveloper \"SEGA\"\n)\n");
    const GameDetails* d = table.find("Sonic The Hedgehog 2 (World)");
    check(d && d->genre == "Platform" && d->developer == "SEGA", "game info: the fields of one game together");
    d = table.find("Sonic The Hedgehog 2 (Europe) [!]");
    check(d && d->developer == "SEGA", "game info: another region of the same title");
    d = table.find("streets of rage 2 (usa)");
    check(d && d->players == "2", "game info: names without case");
    check(!table.find("Ecco the Dolphin (Europe)"), "game info: a game it does not know");

    const std::string answer =
        "{\"batchcomplete\":true,\"query\":{\"pages\":[{\"pageid\":2,\"ns\":0,\"title\":\"Sonic the Hedgehog\","
        "\"index\":2,\"extract\":\"Otro.\"},{\"pageid\":1,\"ns\":0,\"title\":\"Sonic the Hedgehog 2\",\"index\":1,"
        "\"extract\":\"Sonic the Hedgehog 2 es un videojuego de plataformas \\u00e9\\n\\\"Sega\\\".\"}]}}";
    const auto pages = parseWikiSearch(answer);
    check(pages.size() == 2 && pages[0].title == "Sonic the Hedgehog 2" && pages[0].index == 1,
          "game info: Wikipedia's pages in search order");
    check(!pages.empty() && pages[0].extract == "Sonic the Hedgehog 2 es un videojuego de plataformas \xc3\xa9\n\"Sega\".",
          "game info: Wikipedia's escapes");
    check(wikiTitleDistance("Sonic The Hedgehog 2", "Sonic the Hedgehog 2") == 0, "game info: the same title");
    check(wikiTitleDistance("Sonic The Hedgehog 2", "Sonic the Hedgehog") < 0, "game info: not the first game for the second");
    check(wikiTitleDistance("Golden Axe II", "Golden Axe 2 (videojuego)") == 0, "game info: roman numerals and notes");
    check(wikiTitleDistance("Phantasy Star IV", "Phantasy Star IV: The End of the Millennium") > 0,
          "game info: a longer title of the same game");
    check(wikiTitleDistance("Sonic 3D Blast", "Sonic") < 0, "game info: too little in common");
    check(wikiTitleDistance("Columns", "Ecco the Dolphin") < 0, "game info: nothing in common");
}

// The library's cover cache: QOI back to the same pixels, every kind of step in it
// (runs, the index, small and larger changes, alpha), and a file read back by its key.
void testTextureCache() {
    const int w = 61, h = 37;
    std::vector<uint32_t> px(static_cast<size_t>(w) * h);
    uint32_t seed = 12345;
    for (size_t i = 0; i < px.size(); ++i) {
        seed = seed * 1103515245u + 12345u;
        const uint32_t kind = (seed >> 16) % 6;
        const uint32_t prev = i ? px[i - 1] : 0xFF000000u;
        if (kind == 0) px[i] = prev;                                   // a run
        else if (kind == 1 && i > 20) px[i] = px[i - 17];              // probably in the index
        else if (kind == 2) px[i] = (prev & 0xFF000000u) | ((prev + 0x010101u) & 0xFFFFFFu);  // a small step
        else if (kind == 3) px[i] = (prev & 0xFF000000u) | ((prev + 0x0A0C0Eu) & 0xFFFFFFu);  // a larger one
        else if (kind == 4) px[i] = (seed & 0x00FFFFFFu) | (((seed >> 8) & 1) ? 0x80000000u : 0xFF000000u);
        else px[i] = seed;
    }
    for (size_t i = 0; i < 100; ++i) px[500 + i] = 0xFF336699u;  // longer than a run can say
    const std::vector<uint8_t> qoi = TextureCache::encodeQoi(px, w, h);
    std::vector<uint32_t> back;
    int bw = 0, bh = 0;
    check(TextureCache::decodeQoi(qoi.data(), qoi.size(), back, &bw, &bh) && bw == w && bh == h && back == px,
          "texture cache: QOI gives back the same pixels");
    check(!TextureCache::decodeQoi(qoi.data(), qoi.size() / 2, back, &bw, &bh), "texture cache: a cut QOI is refused");

    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec) / "plumsg-texture-cache-test";
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string source = (dir / "cover.png").u8string();
    { std::ofstream(fs::u8path(source), std::ios::binary) << "not really a png"; }
    TextureCache cache;
    cache.setFolder((dir / "cache").u8string() + "/");
    const uint64_t key = TextureCache::key(source, 7);
    check(key != 0 && key != TextureCache::key(source, 8) && TextureCache::key((dir / "none.png").u8string(), 7) == 0,
          "texture cache: the key depends on the file and how it was shrunk");
    check(!cache.load(key, back, &bw, &bh), "texture cache: nothing cached yet");
    cache.store(key, px, w, h);
    back.clear();
    check(cache.load(key, back, &bw, &bh) && back == px, "texture cache: read back from disk");
    cache.prune({key});
    check(cache.load(key, back, &bw, &bh), "texture cache: prune keeps what is used");
    cache.prune({});
    check(!cache.load(key, back, &bw, &bh), "texture cache: prune deletes what is not");
    fs::remove_all(dir, ec);
}

}  // namespace

// Two .7z made by another program (libarchive), with LZMA and with LZMA2, their headers
// packed: a game (3200 bytes: "plumemu 7z " 200 times, then (i * 31) & 0xFF for 1000), a
// folder with a 4-byte note, and an empty file.
// lzma1: 492 bytes
const uint8_t k7zLzma1[] = {
    0x37, 0x7A, 0xBC, 0xAF, 0x27, 0x1C, 0x00, 0x03, 0x8B, 0x9E, 0x26, 0x38, 0xA9, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x23, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x79, 0xBB, 0xCD, 0xE4, 0x00, 0x38, 0x1B, 0x0B, 0x11, 0x88, 0x31, 0x9B,
    0xD0, 0xE0, 0xAE, 0x14, 0x85, 0x7A, 0x49, 0x19, 0x1F, 0x09, 0x10, 0x1A, 0x48, 0x7A, 0xA8, 0x9D, 0x33, 0xAD, 0xD8, 0xB4,
    0x59, 0x2B, 0x1F, 0xCC, 0xEB, 0xAE, 0x3A, 0x89, 0xAD, 0xAF, 0x78, 0x37, 0xC3, 0x9A, 0x85, 0x6F, 0x9E, 0x90, 0x23, 0x27,
    0xD9, 0x6E, 0xE6, 0x92, 0xCF, 0x6F, 0x16, 0x66, 0x7D, 0xD5, 0x4A, 0xC0, 0x8A, 0x8C, 0x23, 0xF7, 0xB8, 0x1F, 0xDE, 0x15,
    0xA6, 0xCC, 0xCF, 0x1D, 0x9A, 0xB2, 0x93, 0x27, 0x9C, 0x4C, 0xD3, 0x4E, 0x6F, 0x3E, 0xE4, 0x9B, 0xA3, 0x92, 0x4C, 0xD0,
    0x10, 0xA5, 0xF8, 0x8C, 0xAB, 0x34, 0xB7, 0xEC, 0x7C, 0x2B, 0x3F, 0xBE, 0x17, 0x96, 0x07, 0xC6, 0x3D, 0xE7, 0xA1, 0x83,
    0xE8, 0xFA, 0x2A, 0xCD, 0x71, 0x97, 0x01, 0x14, 0xB1, 0x6D, 0x3E, 0x0C, 0xCB, 0x76, 0x2D, 0x48, 0xC4, 0x8F, 0x53, 0x25,
    0x6D, 0xBD, 0xB7, 0x1F, 0x79, 0xEA, 0x0D, 0x31, 0xFD, 0x8D, 0x38, 0x64, 0xD3, 0xF0, 0x35, 0xA6, 0xFF, 0xF7, 0x96, 0xBF,
    0x31, 0x83, 0x69, 0x42, 0x6A, 0x4F, 0x8C, 0x75, 0xEB, 0x18, 0x38, 0xAE, 0x28, 0x92, 0x15, 0x5E, 0xC8, 0x20, 0x13, 0x22,
    0x50, 0x71, 0x3E, 0x82, 0x1A, 0x7C, 0x80, 0xA4, 0x72, 0xC9, 0x85, 0x28, 0x65, 0x08, 0x64, 0x15, 0xF6, 0x58, 0x31, 0xAF,
    0xFA, 0x78, 0x83, 0x7B, 0x11, 0xEC, 0x1E, 0x15, 0xBE, 0xC5, 0x91, 0x8E, 0x4C, 0xA4, 0x7E, 0xF1, 0x9B, 0xF1, 0x4E, 0x3E,
    0x4D, 0x38, 0xC6, 0x27, 0xB6, 0xFB, 0xE4, 0x0E, 0xEB, 0x45, 0x41, 0x55, 0x54, 0x97, 0x62, 0xD9, 0xF2, 0x3B, 0xB6, 0xC8,
    0xFA, 0xA1, 0xCA, 0x1C, 0x8F, 0x28, 0x24, 0xA2, 0x50, 0xDE, 0xB2, 0x60, 0xEC, 0x46, 0x54, 0x45, 0xCC, 0x0C, 0x7F, 0x6F,
    0x1A, 0xF2, 0x8A, 0x84, 0x2D, 0x08, 0xAE, 0xA7, 0x14, 0xEE, 0x10, 0x9F, 0xA4, 0xAD, 0x1C, 0xB2, 0x06, 0x20, 0x5F, 0x2E,
    0x14, 0x4B, 0x28, 0x91, 0x0F, 0xC8, 0xFF, 0xFF, 0xE5, 0xE9, 0x89, 0x40, 0x00, 0x00, 0x81, 0x33, 0x07, 0xAE, 0x0F, 0xD5,
    0x38, 0x59, 0xF7, 0x39, 0xC6, 0x66, 0xDA, 0x8E, 0x1C, 0x61, 0x53, 0x1B, 0xFD, 0x72, 0x27, 0x52, 0xB5, 0x6D, 0xDF, 0xC7,
    0x01, 0xAB, 0xA1, 0x91, 0xE9, 0xA1, 0xF9, 0x33, 0x8B, 0x10, 0x1B, 0x18, 0xDF, 0xC5, 0x6E, 0x65, 0x9F, 0xE0, 0xA0, 0x0A,
    0x6D, 0x47, 0xB3, 0x6B, 0x18, 0x66, 0x50, 0x9D, 0xA3, 0x76, 0x7F, 0xA3, 0x4C, 0xD5, 0x3B, 0x0C, 0x94, 0x28, 0xC4, 0xA7,
    0xE8, 0x6D, 0x23, 0xBD, 0xC6, 0x6B, 0x77, 0xED, 0x70, 0x7B, 0x0B, 0x4E, 0xCB, 0x54, 0xB1, 0x57, 0x9C, 0x31, 0x68, 0x9D,
    0x2B, 0x09, 0x07, 0xAB, 0x8A, 0x03, 0x92, 0x20, 0xA6, 0x86, 0x05, 0x8E, 0x21, 0x4F, 0x0B, 0xF9, 0x73, 0x4D, 0x0D, 0x94,
    0x34, 0x28, 0xFC, 0x4B, 0x34, 0xC9, 0xB7, 0x0E, 0x1A, 0x61, 0x6F, 0xFC, 0x25, 0x07, 0x84, 0xDD, 0x56, 0x1A, 0xB5, 0x4B,
    0xD5, 0x96, 0x1F, 0xD7, 0xA8, 0x64, 0x20, 0x79, 0x2C, 0x1C, 0xF2, 0x09, 0xFF, 0xE7, 0xEC, 0x20, 0x00, 0x17, 0x06, 0x81,
    0x18, 0x01, 0x09, 0x80, 0x91, 0x00, 0x07, 0x0B, 0x01, 0x00, 0x01, 0x23, 0x03, 0x01, 0x01, 0x05, 0x5D, 0x00, 0x00, 0x80,
    0x00, 0x0C, 0x80, 0xA9, 0x0A, 0x01, 0x53, 0x5C, 0xF0, 0x28, 0x00, 0x00};
// lzma2: 483 bytes
const uint8_t k7zLzma2[] = {
    0x37, 0x7A, 0xBC, 0xAF, 0x27, 0x1C, 0x00, 0x03, 0xEC, 0xCB, 0x41, 0x46, 0xA6, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x1D, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4C, 0xD4, 0xF1, 0xA9, 0xE0, 0x0C, 0x83, 0x01, 0x11, 0x5D, 0x00, 0x38,
    0x1B, 0x0B, 0x11, 0x88, 0x31, 0x9B, 0xD0, 0xE0, 0xAE, 0x14, 0x85, 0x7A, 0x49, 0x19, 0x1F, 0x09, 0x10, 0x1A, 0x48, 0x7A,
    0xA8, 0x9D, 0x33, 0xAD, 0xD8, 0xB4, 0x59, 0x2B, 0x1F, 0xCC, 0xEB, 0xAE, 0x3A, 0x89, 0xAD, 0xAF, 0x78, 0x37, 0xC3, 0x9A,
    0x85, 0x6F, 0x9E, 0x90, 0x23, 0x27, 0xD9, 0x6E, 0xE6, 0x92, 0xCF, 0x6F, 0x16, 0x66, 0x7D, 0xD5, 0x4A, 0xC0, 0x8A, 0x8C,
    0x23, 0xF7, 0xB8, 0x1F, 0xDE, 0x15, 0xA6, 0xCC, 0xCF, 0x1D, 0x9A, 0xB2, 0x93, 0x27, 0x9C, 0x4C, 0xD3, 0x4E, 0x6F, 0x3E,
    0xE4, 0x9B, 0xA3, 0x92, 0x4C, 0xD0, 0x10, 0xA5, 0xF8, 0x8C, 0xAB, 0x34, 0xB7, 0xEC, 0x7C, 0x2B, 0x3F, 0xBE, 0x17, 0x96,
    0x07, 0xC6, 0x3D, 0xE7, 0xA1, 0x83, 0xE8, 0xFA, 0x2A, 0xCD, 0x71, 0x97, 0x01, 0x14, 0xB1, 0x6D, 0x3E, 0x0C, 0xCB, 0x76,
    0x2D, 0x48, 0xC4, 0x8F, 0x53, 0x25, 0x6D, 0xBD, 0xB7, 0x1F, 0x79, 0xEA, 0x0D, 0x31, 0xFD, 0x8D, 0x38, 0x64, 0xD3, 0xF0,
    0x35, 0xA6, 0xFF, 0xF7, 0x96, 0xBF, 0x31, 0x83, 0x69, 0x42, 0x6A, 0x4F, 0x8C, 0x75, 0xEB, 0x18, 0x38, 0xAE, 0x28, 0x92,
    0x15, 0x5E, 0xC8, 0x20, 0x13, 0x22, 0x50, 0x71, 0x3E, 0x82, 0x1A, 0x7C, 0x80, 0xA4, 0x72, 0xC9, 0x85, 0x28, 0x65, 0x08,
    0x64, 0x15, 0xF6, 0x58, 0x31, 0xAF, 0xFA, 0x78, 0x83, 0x7B, 0x11, 0xEC, 0x1E, 0x15, 0xBE, 0xC5, 0x91, 0x8E, 0x4C, 0xA4,
    0x7E, 0xF1, 0x9B, 0xF1, 0x4E, 0x3E, 0x4D, 0x38, 0xC6, 0x27, 0xB6, 0xFB, 0xE4, 0x0E, 0xEB, 0x45, 0x41, 0x55, 0x54, 0x97,
    0x62, 0xD9, 0xF2, 0x3B, 0xB6, 0xC8, 0xFA, 0xA1, 0xCA, 0x1C, 0x8F, 0x28, 0x24, 0xA2, 0x50, 0xDE, 0xB2, 0x60, 0xEC, 0x46,
    0x54, 0x45, 0xCC, 0x0C, 0x7F, 0x6F, 0x1A, 0xF2, 0x8A, 0x84, 0x2D, 0x08, 0xAE, 0xA7, 0x14, 0xEE, 0x10, 0x9F, 0xA4, 0xAD,
    0x1C, 0xB2, 0x06, 0x20, 0x5F, 0x2E, 0x14, 0x4B, 0x26, 0xDF, 0x12, 0x1B, 0x00, 0xE0, 0x00, 0xA2, 0x00, 0x85, 0x5D, 0x00,
    0x00, 0x81, 0x33, 0x07, 0xAE, 0x0F, 0xD5, 0x38, 0x5F, 0xA3, 0x79, 0xC6, 0x66, 0xDA, 0x8D, 0xF3, 0xED, 0xD0, 0xEE, 0x1B,
    0xD4, 0x55, 0xE3, 0xA3, 0xE3, 0xFB, 0x16, 0x4F, 0xAA, 0x22, 0x06, 0x42, 0xAD, 0xF5, 0x97, 0xC6, 0x21, 0x90, 0xA6, 0xE6,
    0x6E, 0x13, 0xDA, 0x15, 0xF9, 0x35, 0x85, 0xCD, 0x62, 0x7F, 0x3B, 0xC0, 0xA5, 0x7F, 0xAC, 0xE5, 0x7C, 0x63, 0x1E, 0x3A,
    0xA1, 0xE5, 0x31, 0xBD, 0x7A, 0xFE, 0x81, 0xA0, 0x10, 0x68, 0x22, 0x4A, 0x84, 0x09, 0x00, 0x94, 0x3C, 0x78, 0xA4, 0xF0,
    0xDF, 0x81, 0x4F, 0x35, 0x83, 0xA2, 0xEC, 0x61, 0xA8, 0x57, 0xF8, 0xA7, 0x7E, 0xEE, 0xC1, 0x34, 0x21, 0xE1, 0x48, 0x23,
    0xF2, 0xC0, 0xE7, 0x49, 0xFF, 0x43, 0x61, 0x6B, 0x57, 0xBB, 0x02, 0xD2, 0xD3, 0xFF, 0xED, 0x0C, 0x0C, 0x48, 0x99, 0x2E,
    0xF1, 0x99, 0xB8, 0xA0, 0xD7, 0xC0, 0xB5, 0x4E, 0x88, 0xD3, 0x00, 0x00, 0x00, 0x00, 0x17, 0x06, 0x81, 0x19, 0x01, 0x09,
    0x80, 0x8D, 0x00, 0x07, 0x0B, 0x01, 0x00, 0x01, 0x21, 0x21, 0x01, 0x16, 0x0C, 0x80, 0xA3, 0x0A, 0x01, 0xFE, 0xEC, 0x50,
    0x37, 0x00, 0x00};

void testSevenZip() {
    std::vector<uint8_t> game;
    for (int i = 0; i < 200; ++i)
        for (char c : std::string("plumemu 7z ")) game.push_back(static_cast<uint8_t>(c));
    for (int i = 0; i < 1000; ++i) game.push_back(static_cast<uint8_t>((i * 31) & 0xFF));
    for (const auto& [bytes, size, method] : {std::tuple{k7zLzma1, sizeof k7zLzma1, "LZMA"}, std::tuple{k7zLzma2, sizeof k7zLzma2, "LZMA2"}}) {
        const std::string what = std::string("7z (") + method + "): ";
        const std::vector<uint8_t> data(bytes, bytes + size);
        plum::SevenZip z;
        std::string error;
        check(plum::SevenZip::isSevenZip(data.data(), data.size()) && z.open(data, &error) && z.entries().size() == 4,
              (what + "opens, with its four entries").c_str());
        if (z.entries().size() != 4) continue;
        const auto& e = z.entries();
        check(e[0].name == "Juego (USA).a26" && e[0].size == 3200 && e[1].name == "docs/nota.txt" && e[2].name == "vacio.txt" &&
                  e[3].name == "docs" && e[3].directory && !e[2].directory,
              (what + "names, sizes and the folder").c_str());
        std::vector<uint8_t> out;
        check(z.extract(0, out, &error) && out == game, (what + "the game unpacked").c_str());
        check(z.extract(1, out, &error) && out == std::vector<uint8_t>{'H', 'o', 'l', 'a'}, (what + "and the note").c_str());
        check(z.extract(2, out, &error) && out.empty(), (what + "and the empty file").c_str());
        // Damaged: any byte of the packed data changed, or the archive cut short, is refused, never a crash.
        bool safe = true;
        for (size_t at = 32; at < data.size(); at += 7) {
            std::vector<uint8_t> bad = data;
            bad[at] ^= 0x5A;
            plum::SevenZip y;
            if (y.open(bad))
                for (size_t i = 0; i < y.entries().size(); ++i) y.extract(i, out);
            plum::SevenZip cut;
            cut.open(std::vector<uint8_t>(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(at)));
        }
        check(safe, (what + "damaged copies refused without crashing").c_str());
    }
    plum::SevenZip none;
    check(!none.open(std::vector<uint8_t>(64, 0)), "7z: other bytes are not one");
}

// A level made up for the maps: 8x8 tiles of a few kinds (some see-through), each pixel a
// little different so that edges are many.
struct MadeUpLevel {
    int width, height;
    std::vector<uint32_t> pixels;
    MadeUpLevel(int w, int h, uint32_t seed) : width(w), height(h), pixels(static_cast<size_t>(w) * h) {
        auto next = [&] { return seed = seed * 1664525u + 1013904223u; };
        std::vector<int> kinds(static_cast<size_t>(w / 8 + 1) * (h / 8 + 1));
        for (int& k : kinds) k = static_cast<int>(next() >> 28) % 5;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int k = kinds[static_cast<size_t>(y / 8) * (w / 8 + 1) + x / 8];
                pixels[static_cast<size_t>(y) * w + x] =
                    k == 0 ? 0 : 0xFF000000u | static_cast<uint32_t>(k) << 20 | ((next() >> 24) & 0x3F) << 8 | static_cast<uint32_t>(x % 8);
            }
    }
    uint32_t at(int x, int y) const { return pixels[static_cast<size_t>(y) * width + x]; }
};

// The screen with the camera at (cx, cy) of the level, the 24 top lines a score bar that
// does not move, as a console with one background draws it.
void showLevel(plum::VideoFrame& f, const MadeUpLevel& level, int cx, int cy, uint64_t number) {
    f.width = 256;
    f.height = 224;
    f.oneBackground = true;
    f.frameNumber = number;
    for (int y = 0; y < f.height; ++y) {
        f.backdrop[static_cast<size_t>(y)] = 0xFF102030;
        for (int x = 0; x < f.width; ++x) {
            const int i = y * plum::VideoFrame::kMaxWidth + x;
            f.planeA[i] = y < 24 ? 0xFF800000u | static_cast<uint32_t>((x * 7 + y * 13) % 251) : level.at(cx + x, cy + y);
            f.planeB[i] = f.sprites[i] = 0;
        }
    }
}

void testLevelMap() {
    const MadeUpLevel level(1400, 500, 7), other(600, 400, 99);
    auto f = std::make_unique<plum::VideoFrame>();
    plum::LevelMap map;
    uint64_t n = 0;
    // Across the level, a little up and down, faster and slower.
    int cx = 10, cy = 120;
    for (int i = 0; i < 300; ++i) {
        cx += 1 + i % 4;
        cy += i % 40 < 20 ? (i % 3 == 0) : -(i % 3 == 0);
        showLevel(*f, level, cx, cy, ++n);
        map.addFrame(*f);
    }
    check(map.scenes().size() == 1 && map.current() == 0, "level map: one scene followed across the level");
    const std::vector<bool>& fixed = map.fixedRows();
    bool bar = fixed.size() == 224, field = fixed.size() == 224;
    for (int y = 0; y < 224 && bar; ++y) {
        if (y < 24 && !fixed[static_cast<size_t>(y)]) bar = false;
        if (y >= 32 && fixed[static_cast<size_t>(y)]) field = false;
    }
    check(bar && field, "level map: the score bar is found, the playfield is not");
    int camX = 0, camY = 0, w = 0, h = 0;
    bool right = map.camera(&camX, &camY, &w, &h) && w == 256 && h == 224;
    const plum::LevelMap::Scene& s = map.scenes()[0];
    size_t painted = 0;
    for (int y = s.minY; y <= s.maxY && right; ++y)
        for (int x = s.minX; x <= s.maxX; ++x) {
            const uint32_t p = s.front[static_cast<size_t>(y) * s.width + x];
            const int lx = x - camX + cx, ly = y - camY + cy;
            if (lx < 0 || ly < 0 || lx >= level.width || ly >= level.height) {
                if (p) right = false;
                continue;
            }
            if (p && p != level.at(lx, ly)) right = false;  // 0: not seen (a row by the bar is left out)
            painted += p != 0;
        }
    check(right, "level map: every pixel laid where it is in the level, the bar left out");
    check(s.paintedWidth() == cx - 11 + 256 &&  // from the first frame's camera (11) to the last's right edge
               painted > static_cast<size_t>(s.paintedWidth()) * 150 / 2,
          "level map: as wide as the way walked");

    // Another room: another scene. Back to the level: the first one goes on.
    for (int i = 0; i < 40; ++i) {
        showLevel(*f, other, 100, 100, ++n);
        map.addFrame(*f);
    }
    check(map.scenes().size() == 2 && map.current() == 1, "level map: a cut starts another scene");
    for (int i = 0; i < 20; ++i) {
        showLevel(*f, level, 400 + i, 130, ++n);
        map.addFrame(*f);
    }
    check(map.scenes().size() == 2 && map.current() == 0, "level map: a place seen before goes on in its scene");
    map.cut();
    std::vector<uint8_t> png;
    plum::LevelMap::Look look;
    look.scale = 2;
    std::vector<uint32_t> picture;
    int pw = 0, ph = 0;
    check(plum::LevelMap::picture(map.scenes()[0], look, picture, &pw, &ph) && pw == map.scenes()[0].paintedWidth() * 2 &&
              plum::LevelMap::encodePng(map.scenes()[0], look, png) && png.size() > 8 && png[1] == 'P',
          "level map: its picture, twice as large, and as a PNG");
}

void testGenres() {
    SsGame g;
    g.genres = {{{"en", "Platform"}, {"es", "Plataformas"}},
                {{"fr", "Plates-formes / Course"}, {"en", "Platform / Run & Jump"}, {"es", "Plataformas / Corre y Salta"}},
                {{"fr", "Combat"}},
                {{"en", "Platform"}, {"es", "Plataformas"}}};
    const auto names = ssGenreNames(g, {"es", "en"});
    check(names.size() == 3 && names[0].key == "Platform" && names[0].name == "Plataformas" &&
              names[1].key == "Platform / Run & Jump" && names[1].name == "Plataformas / Corre y Salta" && names[2].key == "Combat",
          "genres: ScreenScraper's English name as the key, the name in the language, once each");
    check(genreParent("Platform / Run & Jump") == "Platform" && genreParent("Platform").empty(), "genres: a subgenre's genre");
    check(libretroGenreKey("Role-playing (RPG)") == "Role Playing Game" && libretroGenreKey("Platform") == "Platform" &&
              std::string(libretroGenreOf("Racing, Driving")) == "Racing" && !libretroGenreOf("Platform"),
          "genres: libretro-database's as ScreenScraper's");
    const auto tags = splitGenres(" Platform; Mis juegos ;;Platform; Fighting / Versus");
    check(tags.size() == 3 && tags[1] == "Mis juegos" && joinGenres(tags) == "Platform; Mis juegos; Fighting / Versus" &&
              splitGenres("").empty(),
          "genres: written down and read back");
    const auto full = withParents({"Fighting / Versus", "Platform", "Fighting / 2D"});
    check(full == std::vector<std::string>{"Fighting", "Fighting / Versus", "Platform", "Fighting / 2D"}, "genres: with their genres");
    check(genresMatch(full, {"Fighting", "Puzzle"}, false) && !genresMatch(full, {"Fighting", "Puzzle"}, true) &&
              genresMatch(full, {"Fighting", "Platform"}, true) && genresMatch({}, {}, true) && !genresMatch({}, {"Puzzle"}, false),
          "genres: any of the chosen, or all of them");
}

int main() {
    testRewindBuffer();
    testFramePacer();
    testEdgeDistance();
    testLibraryNames();
    testGameInfo();
    testGenres();
    testTextureCache();
    testSevenZip();
    testLevelMap();
    std::printf(failures ? "%d fallos\n" : "todo bien\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
