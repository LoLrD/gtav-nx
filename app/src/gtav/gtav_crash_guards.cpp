#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>

#include <atomic>
#include <cstdint>

REXCVAR_DEFINE_BOOL(gtav_guard_cleared_objects, true, "GTAV",
                    "sub_8281E5F0 skips an object of sub_8282C548's list whose vtable is 0 (cleared while still "
                    "listed) instead of calling through address 0: Mission Failed in the prologue (gtav-recomp #3)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {

uint32_t LoadBe32(const uint8_t* base, uint32_t addr) {
  const uint8_t* p = base + addr;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

}  // namespace

REX_EXTERN(__imp__sub_8281E5F0);
REX_HOOK_RAW(sub_8281E5F0) {
  const uint32_t object = ctx.r3.u32;
  if (REXCVAR_GET(gtav_guard_cleared_objects) && object >= 0x10000 && LoadBe32(base, object) == 0) {
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1, std::memory_order_relaxed) < 8) {
      REXLOG_WARN("[guard] sub_8281E5F0: object {:08X} has no vtable (cleared while listed), skipped; lr {:08X}",
                  object, uint32_t(ctx.lr));
    }
    return;
  }
  __imp__sub_8281E5F0(ctx, base);
}
