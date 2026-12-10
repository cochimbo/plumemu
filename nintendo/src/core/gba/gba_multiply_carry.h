#pragma once

#include <cstdint>

namespace plumnin::gba {

// The carry flag the ARM7TDMI leaves after a multiply that sets the flags: the bit its
// barrel shifter last shifts out while it puts the Booth multiplier's partial results back
// in place. ARM's manual calls it meaningless; it is what the hardware does.
// `multiplicand` is Rm and `multiplier` Rs; `accumulator` the value added (0 if none).
enum class MultiplyKind { Short, LongSigned, LongUnsigned };
bool multiplyCarry(MultiplyKind kind, uint32_t multiplicand, uint32_t multiplier, uint64_t accumulator);

}  // namespace plumnin::gba
