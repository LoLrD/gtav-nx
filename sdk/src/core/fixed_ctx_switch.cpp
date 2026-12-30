// renut-ultimate (2026-12-14, game-code idea 267; rex/ppc/fixed_ctx.h): the way from host code into the generated code, which finds the
// guest registers (PPCContext) in x27 instead of taking them as an argument and keeping them.
//
// RexGuestCall(ctx, base, function): x27 = ctx, function(ctx, base), the caller's x27 back. x27 is a register a function has to leave as it
// found it, and the generated code never writes it, so it lasts over everything the game calls: the hooks, the kernel's functions, a guest
// thread's switch to another and back, a host fiber's (both save it). A hook that calls the game again comes through here again, also
// with a PPCContext of its own. The .cfi lines let an exception thrown in a hook pass through.
//
// In assembly because x27 may not be declared in host code. Not in an LTO link (app/CMakeLists.txt, _banjo_sdk_no_lto): its symbol is
// in top-level assembly.
#include <rex/platform.h>

#if REX_PLATFORM_SWITCH && defined(__aarch64__)
__asm__(
    ".pushsection .text.hot.rex_guest_call, \"ax\", %progbits\n"
    ".p2align 4\n"
    ".globl RexGuestCall\n"
    ".type RexGuestCall, %function\n"
    "RexGuestCall:\n"
    "  .cfi_startproc\n"
    "  stp x27, x30, [sp, #-16]!\n"
    "  .cfi_def_cfa_offset 16\n"
    "  .cfi_offset 27, -16\n"
    "  .cfi_offset 30, -8\n"
    "  mov x27, x0\n"
    "  blr x2\n"
    "  ldp x27, x30, [sp], #16\n"
    "  .cfi_restore 30\n"
    "  .cfi_restore 27\n"
    "  .cfi_def_cfa_offset 0\n"
    "  ret\n"
    "  .cfi_endproc\n"
    ".size RexGuestCall, . - RexGuestCall\n"
    ".popsection\n");

#if defined(RENUT_FIXED_CTX_CHECK)
#include <atomic>
#include <cstddef>
#include <cstdint>

#include <rex/logging.h>
#include <rex/ppc/func.h>

extern "C" char _start;

namespace {

constexpr size_t kPairs = 512;
std::atomic<uint64_t> g_pairs[kPairs];

uint32_t InImage(const void* at) {
  return uint32_t(reinterpret_cast<uintptr_t>(at) - reinterpret_cast<uintptr_t>(&_start));
}

bool FirstTime(uint64_t pair) {
  size_t slot = (pair * 0x9E3779B97F4A7C15ull) >> 55;
  for (size_t i = 0; i < kPairs; ++i, slot = (slot + 1) % kPairs) {
    uint64_t seen = g_pairs[slot].load(std::memory_order_relaxed);
    if (seen == 0 && g_pairs[slot].compare_exchange_strong(seen, pair, std::memory_order_relaxed)) return true;
    if (seen == pair) return false;
  }
  return false;
}

}  // namespace

extern "C" [[gnu::cold]] void RexCtxMismatch(PPCFunc* function, const char* name, PPCContext& registers, uint8_t* base,
                                             const void* caller) {
  if (FirstTime(uint64_t(InImage(name)) << 32 | InImage(caller))) {
    REXLOG_WARN("[fixed ctx] {} entered without its registers in x27, called from image+{:#x}", name, InImage(caller));
    rex::FlushLogging();
  }
  RexGuestCall(registers, base, function);
}

extern "C" size_t RexCtxNextPair(size_t slot, const char** name, uint32_t* caller) {
  for (; slot < kPairs; ++slot) {
    const uint64_t pair = g_pairs[slot].load(std::memory_order_relaxed);
    if (pair == 0) continue;
    *name = &_start + (pair >> 32);
    *caller = uint32_t(pair);
    return slot + 1;
  }
  return 0;
}
#endif
#endif
