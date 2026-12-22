#include "gtav/free_list_pop.h"
#include "gtav/gtav_guest.h"

#include <rex/hook.h>
#include <rex/ppc.h>

#include <cstdint>

REX_EXTERN(__imp__sub_83570218);
REX_EXTERN(__imp__sub_831BC380);
REX_EXTERN(__imp__sub_823C3D00);

#if defined(__aarch64__)

namespace {

using namespace gtav::guest;

void AddOne(uint8_t* counter) {
  auto* at = reinterpret_cast<uint32_t*>(counter);
  uint32_t old = __atomic_load_n(at, __ATOMIC_RELAXED);
  while (!__atomic_compare_exchange_n(at, &old, __builtin_bswap32(__builtin_bswap32(old) + 1), false, __ATOMIC_ACQ_REL,
                                      __ATOMIC_RELAXED)) {
  }
}

void TakeIndex(PPCContext& ctx, uint8_t* base, uint32_t limit) {
  const uint32_t at = ctx.r3.u32;
  uint8_t* list = Host(base, at);
  const uint32_t index = gtav::free_list::PopIndex(list, limit);
  if (index == gtav::free_list::kNone) {
    ctx.r3.s64 = -1;
    return;
  }
  AddOne(list + 4);
  gtav::MarkCards(base, at, 8);
  ctx.r3.u64 = index;
}

}  // namespace

REX_HOOK_RAW(sub_83570218) {
  const uint32_t at = ctx.r3.u32;
  ctx.r3.u64 = gtav::free_list::PopNode(Host(base, at), base, kHighOffset);
  gtav::MarkCards(base, at, 8);
}

REX_HOOK_RAW(sub_831BC380) { TakeIndex(ctx, base, 768); }

REX_HOOK_RAW(sub_823C3D00) { TakeIndex(ctx, base, 256); }

#else

REX_HOOK_RAW(sub_83570218) { __imp__sub_83570218(ctx, base); }

REX_HOOK_RAW(sub_831BC380) { __imp__sub_831BC380(ctx, base); }

REX_HOOK_RAW(sub_823C3D00) { __imp__sub_823C3D00(ctx, base); }

#endif
