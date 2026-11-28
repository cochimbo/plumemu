#pragma once

// plumemu takes the place of plumsg (Sega) and plumnin (Nintendo). The first time it
// starts, with no plumemu.ini yet, it takes in what they kept: their savestates, cheats,
// profiles, covers, game data, instrument editor files and recordings are copied into
// plumemu's folder (a file plumemu already has stays as it is), and plumemu.ini starts
// from plumsg.ini (or plumnin.ini) with plumnin's library folders and second pad added.
// Nothing of theirs is moved or deleted: they still work as before.
#include <string>
#include <vector>

namespace plumemu {

// One of the old programs: its folder (ending in a separator) and its .ini's name.
struct OldProgram {
    std::string dir;
    std::string iniName;  // "plumsg.ini" or "plumnin.ini"
    bool nintendo = false;
};

// Where plumsg and plumnin keep their data, seen from plumemu's folder `dir`: beside it in
// the same place (SDL_GetPrefPath's plumsg/plumsg and plumnin/plumnin, next to plumemu/plumemu),
// and `dir` itself when it is a portable folder that has their .ini.
std::vector<OldProgram> oldPrograms(const std::string& dir);

// What was taken in, for the log.
struct Migration {
    std::vector<std::string> from;  // the old programs' folders it came from
    int files = 0;                  // copied
};

// Copies the old programs' data into `dir` (plumemu's folder, ending in a separator) and
// writes `ini` (plumemu.ini), unless `ini` exists already. plumsg first, so that its
// settings win where both have them.
Migration migrateOldData(const std::string& dir, const std::string& ini, const std::vector<OldProgram>& old);

}  // namespace plumemu
