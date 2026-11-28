#pragma once

// plumsg-headless's command line (headless.cpp), as a function: plumsg-headless is only this
// (main.cpp), and plumemu-headless calls it for a game of this core's consoles.
namespace plumsg {

// Returns the exit code, as main would.
int headlessMain(int argc, char** argv);

}  // namespace plumsg
