// sub_824801B8 - a mono 16-bit sound resampled into floats at its volume: tt_pcm.h says how.
// Cortex-A57 (llvm-mca over recorded calls), the mean of twelve: 2,433 cycles against 905 (37 %).
#pragma once
#include "cpu/hot/natives/tt_pcm.h"

namespace tt::native {
inline bool n_824801B8(PPCContext& ctx, uint8_t* base) { return pcm::source<1>(ctx, base); }
}  // namespace tt::native
