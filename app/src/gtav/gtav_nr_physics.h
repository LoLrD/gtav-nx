#pragma once

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <cstdint>

REX_EXTERN(__imp__sub_833D1CF0);
REX_EXTERN(__imp__sub_833D2A28);
REX_EXTERN(__imp__sub_833BBB78);
REX_EXTERN(__imp__sub_833BBBF8);
REX_EXTERN(__imp__sub_833B60B0);
REX_EXTERN(__imp__sub_833B6170);
REX_EXTERN(__imp__sub_833C35C8);
REX_EXTERN(__imp__sub_833F0D00);
REX_EXTERN(__imp__sub_833DBA18);
REX_EXTERN(__imp__sub_833A0858);
REX_EXTERN(__imp__sub_8339B740);
REX_EXTERN(__imp__sub_83773440);
REX_EXTERN(__imp__sub_833B1870);
REX_EXTERN(__imp__sub_833D5C38);
REX_EXTERN(__imp__sub_833D5A40);
REX_EXTERN(__imp__sub_8341B4F8);
REX_EXTERN(sub_833C31F0);

namespace gtav::physics {

constexpr uint32_t kLaneMasks = 0x83D4B140u;
constexpr uint32_t kDiagonal = 0x83990FC0u;
constexpr uint32_t kParallel = 0x83990FE0u;
constexpr uint32_t kPadding = 0x8399F488u;
constexpr uint32_t kSkin = 0x8399F870u;

inline PPCFunc* const kOctreeNext = __imp__sub_833D1CF0;
inline PPCFunc* const kOctreeFirst = __imp__sub_833D2A28;
inline PPCFunc* const kTreeSegment = __imp__sub_833BBB78;
inline PPCFunc* const kTreeSweptSphere = __imp__sub_833BBBF8;
inline PPCFunc* const kTreePreparedSegment = __imp__sub_833B60B0;
inline PPCFunc* const kTreePreparedSweptSphere = __imp__sub_833B6170;
inline PPCFunc* const kBoxAgainstTree = __imp__sub_833C35C8;
inline PPCFunc* const kPropagateImpulse = __imp__sub_833F0D00;
inline PPCFunc* const kBoxAgainstBox = __imp__sub_833DBA18;

inline void TouchExact(PPCContext& ctx, uint8_t* base) { __imp__sub_833A0858(ctx, base); }
inline void ListParts(PPCContext& ctx, uint8_t* base) { __imp__sub_8339B740(ctx, base); }
inline void FillBytes(PPCContext& ctx, uint8_t* base) { __imp__sub_83773440(ctx, base); }
inline void PlacePart(PPCContext& ctx, uint8_t* base) { __imp__sub_833B1870(ctx, base); }
inline void MeetLeaf(PPCContext& ctx, uint8_t* base) { sub_833C31F0(ctx, base); }
inline void ClipFaces(PPCContext& ctx, uint8_t* base) { __imp__sub_833D5C38(ctx, base); }
inline void ClipEdges(PPCContext& ctx, uint8_t* base) { __imp__sub_833D5A40(ctx, base); }
inline void MeetEdges(PPCContext& ctx, uint8_t* base) { __imp__sub_8341B4F8(ctx, base); }

bool OctreeNext(PPCContext& ctx, uint8_t* base);
bool OctreeFirst(PPCContext& ctx, uint8_t* base);
bool TreeSegment(PPCContext& ctx, uint8_t* base);
bool TreeSweptSphere(PPCContext& ctx, uint8_t* base);
bool TreePreparedSegment(PPCContext& ctx, uint8_t* base);
bool TreePreparedSweptSphere(PPCContext& ctx, uint8_t* base);
bool BoxAgainstTree(PPCContext& ctx, uint8_t* base);
bool SeeLeaf(PPCContext& ctx, uint8_t* base);
bool PropagateImpulse(PPCContext& ctx, uint8_t* base);
bool BoxAgainstBox(PPCContext& ctx, uint8_t* base);

}  // namespace gtav::physics
