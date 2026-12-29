// From fh1-nx (github.com/KazekiKitten/fh1-nx at d4ba17eaf, GPL-3.0), app/src/fh1_d3d_registros_nativo.h and
// app/src/fh1_marco_nativo.h and app/src/fh1_d3d_constantes_nativo.h, the parts named here. Reference code of the
// natives library, not built: see natives/README.md. Port 1163 (2026-12-26). Forza Horizon (title 4D5309C9); each
// address is given for the disc and, after the slash, for Title Update 4. Direct3D library code: the state registers'
// flush 82415EA8 / 82445E58, the fetch constants' 82415D50 / 82445D00, SetVertexShaderConstantF with an unaligned
// source 82435E78 / 82465E28, SetTexture 82442528 / 82472748 and the float constants' flush 824168B0 / 82446860 (one
// memcpy where the translation swaps the bytes of 16 vectors twice). Exact by the port's tests (every ring byte). The
// device's offsets are this XDK's: compare them with your game's first.
#pragma once

constexpr uint32_t kAddrAdd140 = FH1_ADDR(0x82C09C08u);

inline uint8_t* Hp(uint8_t* base, uint32_t a) {
#if defined(__SWITCH__) && !defined(__SWITCH2__)  // the Switch 2 has no mirrors: PhysicalHostOffset
  return base + a;
#else
  if (a < fh1::kFinLlano) [[likely]] return base + a;
  return base + a + rex::memory::detail::PhysicalHostOffset(a);
#endif
}

inline bool UnaRegion(uint32_t a, uint32_t n) {
  if (n == 0) return true;
  const uint64_t ultimo = uint64_t(a) + n - 1;
#if defined(__SWITCH__) && !defined(__SWITCH2__)
  return ultimo <= 0xFFFFFFFFull;
#else
  if (ultimo < fh1::kFinLlano) [[likely]] return true;
  return ultimo <= 0xFFFFFFFFull &&
         rex::memory::detail::PhysicalHostOffset(a) ==
             rex::memory::detail::PhysicalHostOffset(uint32_t(ultimo));
#endif
}

inline uint8_t L8(uint8_t* base, uint32_t a) {
  return *Hp(base, a);
}

inline void E8(uint8_t* base, uint32_t a, uint8_t v) {
  *Hp(base, a) = v;
}

inline uint16_t L16(uint8_t* base, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, Hp(base, a), 2);
  return __builtin_bswap16(v);
}

inline uint32_t L32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, Hp(base, a), 4);
  return __builtin_bswap32(v);
}

inline uint64_t L64(uint8_t* base, uint32_t a) {
  uint64_t v;
  std::memcpy(&v, Hp(base, a), 8);
  return __builtin_bswap64(v);
}

inline double Lf32(uint8_t* base, uint32_t a) {
  const uint32_t u = L32(base, a);
  float f;
  std::memcpy(&f, &u, 4);
  return double(f);
}

inline float Lf32Raw(uint8_t* base, uint32_t a) {
  const uint32_t u = L32(base, a);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}

inline void E32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Hp(base, a), &v, 4);
}

inline void E64(uint8_t* base, uint32_t a, uint64_t v) {
  v = __builtin_bswap64(v);
  std::memcpy(Hp(base, a), &v, 8);
}

inline simde__m128 LoadV(const uint8_t* h) {
#if defined(__aarch64__)
  uint8x16_t raw = vld1q_u8(h);
  uint8x16_t rev64 = vrev64q_u8(raw);
  uint8x16_t rev128 = vextq_u8(rev64, rev64, 8);
  return vreinterpretq_f32_u8(rev128);
#else
  return simde_mm_castsi128_ps(simde_mm_shuffle_epi8(
      simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(h)),
      simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(rex::ppc::VectorMaskL))));
#endif
}

inline void StoreV(uint8_t* h, simde__m128 v) {
#if defined(__aarch64__)
  uint8x16_t rev64 = vrev64q_u8(vreinterpretq_u8_f32(v));
  uint8x16_t rev128 = vextq_u8(rev64, rev64, 8);
  vst1q_u8(h, rev128);
#else
  simde_mm_storeu_si128(
      reinterpret_cast<simde__m128i*>(h),
      simde_mm_shuffle_epi8(
          simde_mm_castps_si128(v),
          simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(rex::ppc::VectorMaskL))));
#endif
}

inline float NegBitsF(float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  u ^= UINT32_C(0x80000000);
  std::memcpy(&f, &u, 4);
  return f;
}

inline double FmaS(double a, double b, double c) { return rex::ppc::FmaddsSingle(a, b, c); }

inline double NegBits(double d) {
  uint64_t u;
  std::memcpy(&u, &d, 8);
  u ^= UINT64_C(0x8000000000000000);
  std::memcpy(&d, &u, 8);
  return d;
}

inline void LlamarIndirecta(PPCContext& ctx, uint8_t* base, uint32_t destino) {
  PPCFunc* f = nullptr;
  if (uint64_t(uint32_t(destino - uint32_t(kCodigoBase))) < kCodigoTam + kReservaThunks) [[likely]] {
    f = *reinterpret_cast<PPCFunc**>(base + kImagenBase + kImagenTam +
                                     (uint64_t(destino - uint32_t(kCodigoBase)) * 2));
  }
  if (!f) [[unlikely]] {
    ctx.last_indirect_target = destino;
    f = rex::runtime::ResolveIndirectFunction(destino);
  }
  f(ctx, base);
}

// ---------------------------------------------------------------------------
// 1. D3DDevice::FlushStateRegisters (sub_82415EA8)
//    Generated: generated/default/pinyon_shift_recomp.207.cpp:182-337
//    sub_82415EA8(device = r3, mask = r4, reg = r5, shadow = r6) -> void
// ---------------------------------------------------------------------------
inline void ProcesarEstados(PPCContext& ctx, uint8_t* base) {
  uint64_t mask = ctx.r4.u64;
  if (mask == 0) [[unlikely]] {
    __imp__sub_82415EA8(ctx, base);
    return;
  }

  const uint64_t saved_lr = ctx.lr;
  const uint32_t device = ctx.r3.u32;
  uint32_t reg = ctx.r5.u32;
  uint32_t shadow_m4 = ctx.r6.u32 - 4u;
  uint32_t write = L32(base, device + 48);

  const uint32_t r1_orig = ctx.r1.u32;
  bool frame_pushed = false;
  auto push_frame = [&]() {
    if (!frame_pushed) [[unlikely]] {
      const uint32_t sp = r1_orig - 144u;
      E32(base, sp, r1_orig);
      ctx.r1.u32 = sp;
      frame_pushed = true;
    }
  };

  do {
    const uint32_t lz = static_cast<uint32_t>(__builtin_clzll(mask));
    const uint32_t limit = L32(base, device + 52);
    shadow_m4 += (lz << 2);
    mask <<= lz;
    const uint64_t inv = ~mask;
    const uint32_t run_count = (inv == 0) ? 64u : static_cast<uint32_t>(__builtin_clzll(inv));
    const uint32_t reg_base = reg + lz;
    const uint32_t run_bytes = run_count << 2;
    const uint32_t need_end = write + run_bytes;

    if (need_end >= limit) [[unlikely]] {
      push_frame();
      ctx.r3.u64 = device;
      ctx.r4.u64 = write;
      ctx.r5.u64 = reg_base;
      ctx.r6.u64 = shadow_m4;
      ctx.r7.u64 = run_count;
      ctx.r8.u64 = 1u;
      ctx.lr = FH1_ADDR(0x82415F14);
      __imp__sub_824679E8(ctx, base);
      write = ctx.r3.u32;
      shadow_m4 += run_bytes;
      reg = reg_base + run_count;
      mask = (run_count >= 64u) ? 0ull : (mask << run_count);
      continue;
    }

    const uint32_t hdr = ((run_count - 1u) << 16) | reg_base;
    write += 4u;
    E32(base, write, hdr);

    const uint32_t src_addr = shadow_m4 + 4u;
    const uint32_t dst_addr = write + 4u;
    const bool non_overlap =
        (uint64_t(dst_addr) >= uint64_t(src_addr) + run_bytes) ||
        (uint64_t(src_addr) >= uint64_t(dst_addr) + run_bytes);
    if (non_overlap && UnaRegion(src_addr, run_bytes) && UnaRegion(dst_addr, run_bytes)) [[likely]] {
      std::memcpy(Hp(base, dst_addr), Hp(base, src_addr), run_bytes);
    } else {
      for (uint32_t i = 0; i < run_count; ++i) {
        uint32_t raw;
        std::memcpy(&raw, Hp(base, src_addr + (i << 2)), 4);
        std::memcpy(Hp(base, dst_addr + (i << 2)), &raw, 4);
      }
    }

    shadow_m4 += run_bytes;
    write += run_bytes;
    reg = reg_base + run_count;
    mask = (run_count >= 64u) ? 0ull : (mask << run_count);
  } while (mask != 0);

  E32(base, device + 48, write);

  if (frame_pushed) {
    ctx.r1.u32 = r1_orig;
  }
  ctx.lr = saved_lr;
}

// ---------------------------------------------------------------------------
// 2. D3DDevice::FlushFetchConstants (sub_82415D50)
//    Generated: generated/default/pinyon_shift_recomp.78.cpp:214-459
//    sub_82415D50(device = r3, mask = r4) -> void
// ---------------------------------------------------------------------------
inline void ProcesarFetch(PPCContext& ctx, uint8_t* base) {
  uint64_t mask = ctx.r4.u64;
  if (mask == 0) [[unlikely]] {
    __imp__sub_82415D50(ctx, base);
    return;
  }

  const uint64_t saved_lr = ctx.lr;
  const uint32_t device = ctx.r3.u32;
  uint32_t reg = 18432u;  // 0x4800 (XE_GPU_REG_SHADER_CONSTANT_FETCH_00_0)
  uint32_t shadow_m4 = device + 1152u - 4u;
  uint32_t write = L32(base, device + 48);

  const uint32_t r1_orig = ctx.r1.u32;
  bool frame_pushed = false;
  auto push_frame = [&]() {
    if (!frame_pushed) [[unlikely]] {
      const uint32_t sp = r1_orig - 144u;
      E32(base, sp, r1_orig);
      ctx.r1.u32 = sp;
      frame_pushed = true;
    }
  };

  constexpr uint32_t kNopWord = 0x80000000u;

  while (true) {
    const uint32_t lz = static_cast<uint32_t>(__builtin_clzll(mask));
    const uint32_t limit = L32(base, device + 52);
    mask <<= lz;
    const uint64_t inv = ~mask;
    const uint32_t reg_base = reg + lz * 6u;
    const uint32_t run_blocks = (inv == 0) ? 64u : static_cast<uint32_t>(__builtin_clzll(inv));
    shadow_m4 += lz * 24u;
    const uint32_t run_dwords = run_blocks * 6u;
    const uint32_t run_bytes = run_dwords << 2;
    const uint32_t need_end = write + ((run_dwords + 5u) << 2);

    if (need_end >= limit) [[unlikely]] {
      push_frame();
      ctx.r3.u64 = device;
      ctx.r4.u64 = write;
      ctx.r5.u64 = reg_base;
      ctx.r6.u64 = shadow_m4;
      ctx.r7.u64 = run_dwords;
      ctx.r8.u64 = 6u;
      ctx.lr = FH1_ADDR(0x82415DCC);
      __imp__sub_824679E8(ctx, base);
      write = ctx.r3.u32;
      shadow_m4 += run_bytes;
      reg = reg_base + run_dwords;
      mask = (run_blocks >= 64u) ? 0ull : (mask << run_blocks);
      if (mask != 0) {
        continue;
      }
      // Wrap exit (loc_82415DCC tail -> loc_82415E04):
      const uint32_t seg_limit = L32(base, device + 56);
      E32(base, device + 48, write);
      if (write > seg_limit) {
        ctx.r3.u64 = device;
        ctx.lr = FH1_ADDR(0x82415E04);
        __imp__sub_8240CF68(ctx, base);
        write = ctx.r3.u32;
      }
      E32(base, write + 4u, 0x00025000u);
      E32(base, write + 8u, 0u);
      E32(base, write + 12u, 0u);
      E32(base, write + 16u, 0u);
      write += 16u;
      E32(base, device + 48, write);
      break;
    }

    // Fast path (loc_82415E30): 8-byte alignment NOP + Type-0 header + raw 24-byte blocks.
    E32(base, write + 4u, kNopWord);
    write += (write & 7u);
    const uint32_t hdr = ((run_dwords - 1u) << 16) | reg_base;
    write += 4u;
    E32(base, write, hdr);

    const uint32_t src_addr = shadow_m4 + 4u;
    const uint32_t dst_addr = write + 4u;
    const bool non_overlap =
        (uint64_t(dst_addr) >= uint64_t(src_addr) + run_bytes) ||
        (uint64_t(src_addr) >= uint64_t(dst_addr) + run_bytes);
    if (non_overlap && UnaRegion(src_addr, run_bytes) && UnaRegion(dst_addr, run_bytes)) [[likely]] {
      std::memcpy(Hp(base, dst_addr), Hp(base, src_addr), run_bytes);
    } else {
      for (uint32_t b = 0; b < run_blocks; ++b) {
        uint8_t tmp[24];
        const uint32_t s = src_addr + b * 24u;
        const uint32_t d = dst_addr + b * 24u;
        std::memcpy(tmp, Hp(base, s), 8);
        std::memcpy(tmp + 8, Hp(base, s + 8u), 8);
        std::memcpy(tmp + 16, Hp(base, s + 16u), 8);
        std::memcpy(Hp(base, d), tmp, 8);
        std::memcpy(Hp(base, d + 8u), tmp + 8, 8);
        std::memcpy(Hp(base, d + 16u), tmp + 16, 8);
      }
    }

    shadow_m4 += run_bytes;
    write += run_bytes;
    reg = reg_base + run_dwords;
    mask = (run_blocks >= 64u) ? 0ull : (mask << run_blocks);
    if (mask == 0) {
      // Fast exit (loc_82415E54 tail): two 64-bit stores of (37ULL << 44) = 0x0002500000000000.
      constexpr uint64_t kFlushTrailer = UINT64_C(0x0002500000000000);
      E32(base, device + 48, write + 16u);
      E64(base, write + 4u, kFlushTrailer);
      E64(base, write + 12u, kFlushTrailer);
      break;
    }
  }

  if (frame_pushed) {
    ctx.r1.u32 = r1_orig;
  }
  ctx.lr = saved_lr;
}

// ---------------------------------------------------------------------------
// 4. Unaligned shader-constant block upload + dirty-mask OR (sub_82435E78)
//    Generated: generated/default/pinyon_shift_recomp.65.cpp:223-392
//    sub_82435E78(cache = r3, slot = r4, src = r5, count_vec4 = r6, dirty_mask = r7)
//
//    Replaces 120-line lvlx128/lvrx128 + VectorMaskL/R shuffle + REX_BSWAP128 loop
//    with a direct byte-preserving memcpy into (r3 + ((r4 + 120) << 4)) & ~0xFu.
// ---------------------------------------------------------------------------
inline void CopiarConstantesShader(PPCContext& ctx, uint8_t* base) {
  const uint32_t cache = ctx.r3.u32;
  const uint32_t count = ctx.r6.u32;
  if (count > 0x0FFFFFFFu) [[unlikely]] {
    __imp__sub_82435E78(ctx, base);
    return;
  }
  const uint32_t nbytes = count << 4;
  if (nbytes != 0) [[likely]] {
    const uint32_t src = ctx.r5.u32;
    const uint32_t dst_raw = cache + static_cast<uint32_t>((ctx.r4.u32 + 120u) << 4);
    const uint32_t dst = dst_raw & ~0xFu;
    const bool non_overlap =
        (uint64_t(dst) >= uint64_t(src) + nbytes) ||
        (uint64_t(src) >= uint64_t(dst) + nbytes);
    if (!non_overlap || !UnaRegion(src, nbytes) || !UnaRegion(dst, nbytes) ||
        !UnaRegion(cache, 8u)) [[unlikely]] {
      __imp__sub_82435E78(ctx, base);
      return;
    }
    std::memcpy(Hp(base, dst), Hp(base, src), nbytes);
  } else if (!UnaRegion(cache, 8u)) [[unlikely]] {
    __imp__sub_82435E78(ctx, base);
    return;
  }
  E64(base, cache, L64(base, cache) | ctx.r7.u64);
}

}  // namespace fh1::d3d_registros

namespace fh1::marco {  // with fh1_nativo_comun.h's cpu::E32, Hp, L32

// ---- 5. sub_82442528 -------------------------------------------------------------------------------------------------

// a with the bits of mascara taken from b (rlwimi without rotation).
constexpr uint32_t Mezcla(uint32_t a, uint32_t b, uint32_t mascara) { return (a & ~mascara) | (b & mascara); }

inline void PonerTextura(PPCContext& ctx, uint8_t* base) {
  const MemGuest m{base};
  const uint32_t ranura = ctx.r4.u32, textura = ctx.r5.u32;
  const MemPlana disp{Hp(base, ctx.r3.u32)}, enlace{disp.H((ranura + 3230) * 4)}, p{disp.H((ranura + 48) * 24)};
  const uint32_t anterior = L32(enlace, 0);
  uint32_t valla = 0;
  if (anterior) {
    valla = L32(disp, 11036);
    // The outgoing texture goes on the recorded command buffer's reference list.
    if (!valla && (L32(disp, 11040) & L32(m, anterior))) [[unlikely]] {
      __imp__sub_82442528(ctx, base);
      return;
    }
  }
  if (textura) {
    const MemPlana t{Hp(base, textura)};
    // Texture header +28: the six words of a fetch constant. The guest address goes in as a physical one.
    const uint32_t t0 = L32(t, 28), t1 = L32(t, 32), t2 = L32(t, 36);
    const uint32_t t3 = L32(t, 40), t4 = L32(t, 44), t5 = L32(t, 48);
    const uint32_t p0 = L32(p, 0), p1 = L32(p, 4), p3 = L32(p, 12), p4 = L32(p, 16), p5 = L32(p, 20);
    const uint32_t nivel_min = std::max<uint32_t>((t4 >> 2) & 15, disp.H(ranura)[12356]);
    const uint32_t nivel_max = std::min<uint32_t>((t4 >> 6) & 15, disp.H(ranura)[12382]);
    E32(p, 0, Mezcla(t0, p0, 0x003FFC00u));
    E32(p, 4, Mezcla((((t1 >> 20) + 512) & 0x1000) + (t1 & 0x1FFFFFFFu), p1, 0x800u));
    E32(p, 8, t2);
    E32(p, 12, Mezcla(t3, p3, 0x7FF80000u));
    E32(p, 16, (p4 & 0xFFFFFC03u) | ((nivel_min << 2) & 0x3Cu) | (nivel_max << 6));
    E32(p, 20, Mezcla((((t5 >> 20) + 512) & 0x1000) + (t5 & 0x1FFFFE00u), p5, 0x1FFu));
    uint64_t sucio;
    std::memcpy(&sucio, disp.H(24), 8);
    sucio |= __builtin_bswap64(ctx.r6.u64);
    std::memcpy(disp.H(24), &sucio, 8);
  } else {
    E32(p, 0, L32(p, 0) & ~3u);
  }
  E32(enlace, 0, textura);
  if (valla) E32(m, anterior + 8, valla);
}

}  // namespace fh1::marco


// FH1-nx: D3DDevice::FlushFloatConstants (sub_824168B0), written by hand.
//
// Header only: the hook (fh1_d3d_constantes_nativo.cpp) and the host test
// (tools/tests/d3d_constantes_test.cpp) include it.
//
// WHAT IT IS (from generated/default/pinyon_shift_recomp.173.cpp:238-510):
//   sub_824168B0(device = r3, mask = r4, reg = r5, shadow = r6) -> void
//   Flushes every contiguous run of set bits in the 64-bit dirty constant mask `mask`
//   (each bit = 4 float4 constants = 16 dwords = 64 bytes) from the device's shadow array
//   (`shadow`) into the GPU command ring (`write = L32(device + 48)`, limit `L32(device + 52)`):
//     - If `write + (reg_count + 3) * 4 >= limit`, delegates that run to `__imp__sub_824679E8`.
//     - Otherwise emits 0..3 alignment NOP words (`0x80000000`) so the payload starts 16-byte
//       aligned, writes the PM4 Type-0 header `((reg_count - 1) << 16) | reg_base`, and copies
//       `run_blocks * 64` raw bytes verbatim from shadow to ring.
//     - Writes the updated ring pointer back to `device + 48`.
//
// WHY IT WAS HOT:
//   Called twice per draw call (VS & PS constants) on the Game Render thread (825A6320),
//   including recorded command buffers and tiled passes. The recompiled loop saved 10 GPRs,
//   pushed a 176-byte guest stack frame unconditionally, used volatile guest loads/stores,
//   and ran EIGHT 128-bit byte-swaps (REX_BSWAP128 on load AND on store) per 64 bytes just
//   to copy raw bytes unchanged from shadow to ring!
//
// OPTIMISATIONS:
//   - Lazy guest stack frame pushed only on the rare (<1%) ring-wrap call to __imp__sub_824679E8.
//   - Single std::memcpy(ring, shadow, run_blocks * 64) for 16-byte aligned flat-region runs
//     (zero byte-swaps, zero volatile overhead, full NEON LDP/STP bandwidth).
//   - Exact masked-address 16-byte fallback if shadow or ring is ever non-16-byte aligned or
//     crosses a physical memory view boundary.


#include <cstdint>
#include <cstring>

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

#include "fh1_mem_invitado.h"
#include "fh1_tu4_natives.h"

extern "C" REX_FUNC(__imp__sub_824168B0);
extern "C" REX_FUNC(__imp__sub_824679E8);

namespace fh1::d3d_constantes {

inline uint8_t* Hp(uint8_t* base, uint32_t a) {
  if (a < fh1::kFinLlano) [[likely]] return base + a;
  return base + a + rex::memory::detail::PhysicalHostOffset(a);
}

inline bool UnaRegion(uint32_t a, uint32_t n) {
  if (n == 0) return true;
  const uint64_t ultimo = uint64_t(a) + n - 1;
  return ultimo <= 0xFFFFFFFFull &&
         rex::memory::detail::PhysicalHostOffset(a) == rex::memory::detail::PhysicalHostOffset(uint32_t(ultimo));
}

inline uint32_t L32(uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, Hp(base, a), 4);
  return __builtin_bswap32(v);
}

inline void E32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Hp(base, a), &v, 4);
}

inline void Procesar(PPCContext& ctx, uint8_t* base) {
  uint64_t mask = ctx.r4.u64;
  if (mask == 0) [[unlikely]] {
    // Generated code is a do-while; delegate degenerate mask == 0 to preserve exact behavior.
    __imp__sub_824168B0(ctx, base);
    return;
  }

  const uint64_t saved_lr = ctx.lr;
  const uint32_t device = ctx.r3.u32;
  uint32_t reg = ctx.r5.u32;
  uint32_t shadow_m4 = ctx.r6.u32 - 4u;
  uint32_t write = L32(base, device + 48);

  const uint32_t r1_orig = ctx.r1.u32;
  bool frame_pushed = false;
  auto push_frame = [&]() {
    if (!frame_pushed) [[unlikely]] {
      const uint32_t sp = r1_orig - 176u;
      E32(base, sp, r1_orig);
      ctx.r1.u32 = sp;
      frame_pushed = true;
    }
  };

  constexpr uint32_t kNopWord = 0x80000000u;

  do {
    const uint32_t lz = static_cast<uint32_t>(__builtin_clzll(mask));
    const uint32_t limit = L32(base, device + 52);
    shadow_m4 += (lz << 6);
    mask <<= lz;
    const uint64_t inv = ~mask;
    const uint32_t run_blocks = (inv == 0) ? 64u : static_cast<uint32_t>(__builtin_clzll(inv));
    const uint32_t reg_base = reg + (lz << 4);
    const uint32_t reg_count = run_blocks << 4;
    const uint32_t need_end = write + ((reg_count + 3u) << 2);

    if (need_end >= limit) [[unlikely]] {
      push_frame();
      ctx.r3.u64 = device;
      ctx.r4.u64 = write;
      ctx.r5.u64 = reg_base;
      ctx.r6.u64 = shadow_m4;
      ctx.r7.u64 = reg_count;
      ctx.r8.u64 = 16u;
      ctx.lr = FH1_ADDR(0x82416934);
      __imp__sub_824679E8(ctx, base);
      write = ctx.r3.u32;
      shadow_m4 += (reg_count << 2);
      reg = reg_base + reg_count;
      mask = (run_blocks >= 64u) ? 0ull : (mask << run_blocks);
      continue;
    }

    // Pad with 0..3 NOP words so the Type-0 payload starts 16-byte aligned (exact match to loc_82416950).
    switch (write & 0xFu) {
      case 4u:
        write += 4u;
        E32(base, write, kNopWord);
        break;
      case 0u:
        E32(base, write + 4u, kNopWord);
        E32(base, write + 8u, kNopWord);
        write += 8u;
        break;
      case 12u:
        E32(base, write + 4u, kNopWord);
        E32(base, write + 8u, kNopWord);
        E32(base, write + 12u, kNopWord);
        write += 12u;
        break;
      default:
        break;
    }

    // PM4 Type-0 header: count - 1 in high 16 bits, register index in low 16 bits.
    const uint32_t hdr = ((reg_count - 1u) << 16) | reg_base;
    write += 4u;
    E32(base, write, hdr);

    const uint32_t bytes = run_blocks << 6;
    const uint32_t src_addr = shadow_m4 + 4u;
    const uint32_t dst_addr = write + 4u;
    const bool aligned16 = ((src_addr | dst_addr) & 0xFu) == 0u;
    const bool non_overlap =
        (uint64_t(dst_addr) >= uint64_t(src_addr) + bytes) ||
        (uint64_t(src_addr) >= uint64_t(dst_addr) + bytes);

    if (aligned16 && non_overlap && UnaRegion(src_addr, bytes) && UnaRegion(dst_addr, bytes)) [[likely]] {
      std::memcpy(Hp(base, dst_addr), Hp(base, src_addr), bytes);
    } else {
      // Exact masked-address 16-byte vector copy matching lvx128/stvx128 at offsets +4,+20,+36,+52.
      uint32_t s = shadow_m4;
      uint32_t d = write;
      for (uint32_t b = 0; b < run_blocks; ++b) {
        uint8_t v0[16], v1[16], v2[16], v3[16];
        std::memcpy(v0, Hp(base, (s + 4u) & ~0xFu), 16);
        std::memcpy(v1, Hp(base, (s + 20u) & ~0xFu), 16);
        std::memcpy(v2, Hp(base, (s + 36u) & ~0xFu), 16);
        std::memcpy(v3, Hp(base, (s + 52u) & ~0xFu), 16);
        std::memcpy(Hp(base, (d + 4u) & ~0xFu), v0, 16);
        std::memcpy(Hp(base, (d + 20u) & ~0xFu), v1, 16);
        std::memcpy(Hp(base, (d + 36u) & ~0xFu), v2, 16);
        std::memcpy(Hp(base, (d + 52u) & ~0xFu), v3, 16);
        s += 64u;
        d += 64u;
      }
    }

    shadow_m4 += bytes;
    write += bytes;
    reg = reg_base + reg_count;
    mask = (run_blocks >= 64u) ? 0ull : (mask << run_blocks);
  } while (mask != 0);

  E32(base, device + 48, write);

  if (frame_pushed) {
    ctx.r1.u32 = r1_orig;
  }
  ctx.lr = saved_lr;
}

}  // namespace fh1::d3d_constantes
