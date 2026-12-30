// sub_82480298 - a stereo 16-bit sound resampled into floats at its volume: tt_pcm.h says how.
// Cortex-A57 (llvm-mca over recorded calls), the mean of twelve: 9,367 cycles against 1,045 (11 %).
#pragma once
#include "cpu/hot/natives/tt_pcm.h"

namespace tt::native {
inline bool n_82480298(PPCContext& ctx, uint8_t* base) { return pcm::source<2>(ctx, base); }
}  // namespace tt::native
