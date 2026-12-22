// banjo-nx (2026-10-22): bulk localized copies, shard 0 of 12 (tools/localize_native.py --bulk writes
// app/generated/hot/banjo_hot_bulk_0.inc from app/src/cpu/hot/localized_bulk.txt; docs/enhancements.md).
#include "cpu/banjo_hot_prelude.h"
#include "hot/n_833CF8A0.h"
#include "hot/n_83165CD0.h"

namespace gtav {
bool TryNative833CF8A0(PPCContext& ctx, uint8_t* base);
bool TryNative83165CD0(PPCContext& ctx, uint8_t* base);
}  // namespace gtav

namespace banjo::hot {
template <>
[[gnu::always_inline]] inline bool TryCustomOverride<&n_833CF8A0::Native>(PPCContext& ctx, uint8_t* base) {
  return gtav::TryNative833CF8A0(ctx, base);
}
template <>
[[gnu::always_inline]] inline bool TryCustomOverride<&n_83165CD0::Native>(PPCContext& ctx, uint8_t* base) {
  return gtav::TryNative83165CD0(ctx, base);
}
}  // namespace banjo::hot

#include "hot/banjo_hot_bulk_0.inc"
