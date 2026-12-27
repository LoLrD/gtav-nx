#include <rex/hook.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/online_play.h>
#include <rex/system/xtypes.h>

#include <cstdint>

REX_EXTERN(__imp__sub_83800EB8);

using rex::X_RESULT;

REX_HOOK_RAW(sub_83800EB8) {
  if (!rex::system::xam::OnlinePlay()) return __imp__sub_83800EB8(ctx, base);
  const uint32_t user = ctx.r4.u32, session_info = ctx.r5.u32, overlapped = ctx.r6.u32;
  rex::system::xam::TakeOverSession(user, session_info);
  rex::system::kernel_state()->CompleteOverlappedImmediate(overlapped, X_ERROR_SUCCESS);
  ctx.r3.u64 = X_ERROR_IO_PENDING;
}
