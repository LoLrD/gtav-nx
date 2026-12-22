#include "gtav/free_list_pop.h"
#include "gtav/gtav_guest.h"

#include <rex/hook.h>
#include <rex/ppc.h>

#include <cstdint>

REX_EXTERN(__imp__sub_83570218);

#if defined(__aarch64__)

using namespace gtav::guest;

REX_HOOK_RAW(sub_83570218) {
  const uint32_t at = ctx.r3.u32;
  ctx.r3.u64 = gtav::free_list::PopNode(Host(base, at), base, kHighOffset);
  gtav::MarkCards(base, at, 8);
}

#else

REX_HOOK_RAW(sub_83570218) { __imp__sub_83570218(ctx, base); }

#endif
