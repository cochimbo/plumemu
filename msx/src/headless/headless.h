#pragma once

namespace plummsx {

// The MSX's headless runner (plumemu-headless with a .rom, .mx1 or .mx2): the options common
// to every runner, and the MSX's own.
int headlessMain(int argc, char** argv);

}  // namespace plummsx
