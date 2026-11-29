#pragma once

namespace plumneo {

// The Neo Geo's headless runner (plumemu-headless with a Neo Geo set): the options common
// to every runner, and the Neo Geo's own (--bios, --aes, --mvs, --unibios).
int headlessMain(int argc, char** argv);

}  // namespace plumneo
