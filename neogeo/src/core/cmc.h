// The encryption of the later Neo Geo cartridges, undone as their chips do, so MAME's sets
// play as they are dumped: the NEO-CMC (CMC42 and CMC50) scrambles the sprites' C ROMs,
// with the fix layer's tiles kept at their end, and the CMC50 the Z80's M1 ROM too; the
// NEO-PCM2 scrambles the samples' V ROMs; and the NEO-SMA, the KOF 2002 board and the NEO-PVC
// scramble the 68000's program.
//
// The algorithms and their tables come from MAME's Neo Geo protection devices
// (prot_cmc.cpp, prot_pcm2.cpp, prot_sma.cpp, prot_kof2k2.cpp and prot_pvc.cpp,
// BSD-3-Clause, copyright S. Smith, David Haywood, Fabio Priuli, Razoola, Mr.K and the MAME
// team), and the key of each game from MAME's sets.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "game_file.h"

namespace plumneo {
namespace cmc {

// The sprites' tiles (the C ROMs' bytes, each pair of chips interleaved) decrypted with the
// game's key, by a CMC42 or a CMC50.
void decryptSprites(std::vector<uint8_t>& c, bool cmc50, int key);
// The fix layer's tiles, `size` bytes, from the end of the decrypted sprites.
std::vector<uint8_t> fixFromSprites(const std::vector<uint8_t>& c, size_t size);
// The CMC50's M1 ROM: its first 512 KB unscrambled with the key its first 64 KB sum to.
void decryptM1(std::vector<uint8_t>& m);
// NEO-PCM2: the V ROMs' words swapped in blocks of `block` bytes (Metal Slug 4, Rage of the
// Dragons, Pochi and Nyaa), or, on the later cartridges, scrambled with the game's table
// (`table`, 0-6) over their first 16 MB.
void pcm2Decrypt(std::vector<uint8_t>& v, int block);
void pcm2Swap(std::vector<uint8_t>& v, int table);

// The 68000's program of a cartridge that encrypts it too, known by its set's name: the
// NEO-SMA's (King of Fighters '99 and 2000, Garou, Metal Slug 3), the KOF 2002 board's (and
// Matrimelee's, Samurai Shodown V's) and the NEO-PVC's (Metal Slug 5, SNK vs. Capcom, KOF
// 2003). Only those sets, not their clones, whose bootlegs scramble it their own way.
// `chips` are the P ROMs in order as their files hold them (MAME's dumps, little-endian
// words) and `sma` the SMA chip's own ROM. Into `p` in the 68000's order and laid out as the
// rest of plumemu expects (the SMA's as 1 MB fixed and 8 MB banked). False if the set is not
// one of those, or a chip is missing.
bool decryptProgram(const std::string& name, const std::vector<std::vector<uint8_t>>& chips, const std::vector<uint8_t>* sma,
                    std::vector<uint8_t>& p);

// The encryption of a set whose fix layer is missing (it is in its C ROMs), known by its name
// (or its parent's) or by its program's NGH number, undone. False if the set is not one of
// those MAME knows as encrypted; then `set` is as it was.
bool decryptSet(RomSet& set, const std::string& parent);

}  // namespace cmc
}  // namespace plumneo
