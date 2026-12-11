#pragma once

#include <memory>

#include "nes_cart.h"

namespace plumnin::nes {

// The mappers kept out of nes_cart.cpp: Nintendo's MMC5 and Konami's VRC chips
// (nes_mmc5.cpp, nes_vrc.cpp). Null for a mapper number they do not handle.
std::unique_ptr<Mapper> makeMmc5();
std::unique_ptr<Mapper> makeVrc(int mapper, int submapper);

}  // namespace plumnin::nes
