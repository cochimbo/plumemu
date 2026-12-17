// What the cores' game_file.cpp files share: reading a game file whole, listing and unpacking
// a .zip, and picking the cartridge out of one. Each core says only which extensions are its own.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace plum {

// The extension of a path, lowercase and with its dot (".zip").
std::string lowerExtension(const std::string& path);
// A whole file into out. False if it is a folder or cannot be opened.
bool readWhole(const std::string& path, std::vector<uint8_t>& out);
// The names of the files in a .zip, without unpacking them (empty if it is not one).
std::vector<std::string> zipFileNames(const std::string& path);

using NamePredicate = std::function<bool(const std::string& name)>;
// The path itself matches, or it is a .zip with a name inside that does.
bool isGameFileBy(const std::string& path, const NamePredicate& wanted);
// The cartridge in a file: the file itself, or the first entry of a .zip that matches. False,
// with why; noCartridge is the (translated) text for a .zip with none.
bool readGameFileBy(const std::string& path, const NamePredicate& wanted, const std::string& noCartridge,
                    std::vector<uint8_t>& rom, std::string* error);

}  // namespace plum
