#pragma once

namespace plumemu {

// The buttons that can be bound, by where they are on a pad, in the order of the
// PadLayout (frontend/buttons.cpp) and of padButtons(): the index of each in InputConfig's
// arrays. They are named after a Mega Drive pad's (as plumsg's .ini named them); on a
// Nintendo console the same place is another button: A is Y, C is A, X is L, Y is X, Z is
// R and Mode is Select (B and Start are the same).
enum class PadSlot { Up, Down, Left, Right, A, B, C, Start, X, Y, Z, Mode, Count };

}  // namespace plumemu
