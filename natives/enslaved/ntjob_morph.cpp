// From Enslaved-NX (github.com/BlackDes1/Enslaved-NX at 60d9c5781, GPL-3.0), app/src/cpu/enslaved_morph_native.cpp.
// Reference code of the natives library, not built: see natives/README.md. Port 1163 (2026-12-26). Enslaved: Odyssey to
// the West, NTJobCode.xex (Ninja Theory's Unreal Engine 3 job module; DmC: Devil May Cry has the same module), XDK
// 2.0.9328: the morph targets' kernel 88010920, four vertices a call, and the module's memcpy 88011030 and copy to
// uncached memory 880114B8. No store cards in the kernel: the vertices are the job's scratch copy. The port saw no
// difference and 0.8 ms less wait; it shows no test.

// enslaved-nx (2026-12-24): the morph target job of the game's second module (NTJobCode.xex at 88000000) in host code.
// Unreal's render thread kicks these jobs (sub_826DF1D0) and yields until they are done: 2.8 ms a frame on the console with
// the main character on screen, 3/4 of it in the 4-vertex kernel below and in the module's own copies of memcpy.
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>
#include <cmath>
#include <cstdint>
#include <cstring>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

REXCVAR_DEFINE_BOOL(enslaved_native_morph, true, "Enslaved",
                    "The morph target job's kernel and copies (NTJobCode.xex) in host code: the same results as the "
                    "game's vector code gives here. Read at start")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);


namespace {
bool On() {
  static const bool on = REXCVAR_GET(enslaved_native_morph);
  return on;
}

// A guest memcpy (dst r3, src r4, bytes r5) in host code; false: the ranges overlap, the game's own order of bytes matters.
bool Copy(PPCContext& ctx, uint8_t* base) {
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32, n = ctx.r5.u32;
  if (!On() || !n)
    return false;
  uint8_t* d = rex::memory::GuestPtr(base, dst);
  const uint8_t* s = rex::memory::GuestPtr(base, src);
  if (d < s + n && s < d + n)
    return false;
  std::memcpy(d, s, n);
  rex::memory::MarkStoreCardsAt(base, dst, n);
  return true;
}
}  // namespace

// r3: the vertices (x, y, z floats and a packed normal, 16 bytes), r4: four deltas of 20 bytes (the same 16 bytes and the
// vertex's index), f1: the target's weight. vertex.xyz += delta.xyz * weight; each byte of the normal += (delta - 127.5) *
// weight, cut and saturated. The four vertices are read before the first is written, as the game does. No store cards: the
// vertices are the job's scratch copy, which it then copies out (sub_88011030).
// Each returns false when the game's own function is to run (tools/ntjob_natives.py writes the calls).
extern "C" bool enslaved_native_88010920(PPCContext& __restrict ctx, uint8_t* base) {
#if defined(__aarch64__)
  if (On()) [[likely]] {
    const uint8_t* const delta = rex::memory::GuestPtr(base, ctx.r4.u32);
    uint8_t* const vertices = rex::memory::GuestPtr(base, ctx.r3.u32);
    const float32x4_t weight = vdupq_n_f32(float(ctx.f1.f64));
    const float32x4_t middle = vdupq_n_f32(127.5f);
    uint8_t* at[4];
    uint8x16_t out[4];
    for (int k = 0; k < 4; ++k) {
      const uint8_t* const s = delta + 20 * k;
      uint16_t index;
      std::memcpy(&index, s + 16, 2);
      at[k] = vertices + size_t(__builtin_bswap16(index)) * 16;
      const uint8x16_t a = vld1q_u8(s), b = vld1q_u8(at[k]);
      const float32x4_t xyz =
          vfmaq_f32(vreinterpretq_f32_u8(vrev32q_u8(b)), vreinterpretq_f32_u8(vrev32q_u8(a)), weight);
      const float32x4_t an = vcvtq_f32_u32(vmovl_u16(vget_high_u16(vmovl_u8(vget_high_u8(a)))));
      const float32x4_t bn = vcvtq_f32_u32(vmovl_u16(vget_high_u16(vmovl_u8(vget_high_u8(b)))));
      const uint16x4_t n = vqmovn_u32(vcvtq_u32_f32(vfmaq_f32(bn, vsubq_f32(an, middle), weight)));
      const uint32x2_t normal = vreinterpret_u32_u8(vqmovn_u16(vcombine_u16(n, n)));
      out[k] = vreinterpretq_u8_u32(
          vsetq_lane_u32(vget_lane_u32(normal, 0), vreinterpretq_u32_u8(vrev32q_u8(vreinterpretq_u8_f32(xyz))), 3));
    }
    for (int k = 0; k < 4; ++k)
      vst1q_u8(at[k], out[k]);
    return true;
  }
#endif
  (void)ctx, (void)base;
  return false;
}

// memcpy (returns dst, r3 as it came) and a copy to uncached memory (returns nothing).
extern "C" bool enslaved_native_88011030(PPCContext& __restrict ctx, uint8_t* base) { return Copy(ctx, base); }
extern "C" bool enslaved_native_880114B8(PPCContext& __restrict ctx, uint8_t* base) { return Copy(ctx, base); }
