#pragma once

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <cstdint>

REX_EXTERN(__imp__sub_833D1CF0);
REX_EXTERN(__imp__sub_833D2A28);
REX_EXTERN(__imp__sub_833A0858);

namespace gtav::physics {

constexpr uint32_t kLaneMasks = 0x83D4B140u;
constexpr uint32_t kDiagonal = 0x83990FC0u;
constexpr uint32_t kSkin = 0x8399F870u;

inline PPCFunc* const kOctreeNext = __imp__sub_833D1CF0;
inline PPCFunc* const kOctreeFirst = __imp__sub_833D2A28;

inline void TouchExact(PPCContext& ctx, uint8_t* base) { __imp__sub_833A0858(ctx, base); }

bool OctreeNext(PPCContext& ctx, uint8_t* base);
bool OctreeFirst(PPCContext& ctx, uint8_t* base);

}  // namespace gtav::physics
