// From nfsmw-nx (github.com/StevensND/nfsmw-nx at b76b62c37, GPL-3.0), app/src/nfsmw/nfsmw_d3d_registros_nativo.cpp,
// the parts named here. Reference code of the natives library, not built: see natives/README.md. Port 1163
// (2026-12-26). Need for Speed: Most Wanted, XDK 2.0.2135 (also Ridge Racer 6's and Zuma's). Direct3D 2.0.2135's flush
// of the changed registers, 825A2AA0 (called by FlushState at every draw), with 825A29E8 for a full ring: a memcpy a
// run of registers. Only integers; the same packets.

// nfsmw - the dump of the changed registers of the game's D3D, in native code.
//
// WHAT sub_825A2AA0 IS
//   An Xbox 360 D3D function that the game calls from FlushState on every draw (~2,400 per
//   frame): it walks a 64-bit mask of registers marked as changed and, for each run of
//   consecutive bits, writes a type-0 PM4 packet into the command ring (header + the values
//   of those registers). It produces a good share of the ~83,000 packets per frame measured
//   on the console.
//
// WHY NATIVE
//   Recompiled, each copied word is a byte-reversed load, a byte-reversed store (both
//   through volatile pointers) and the PowerPC registers reread and rewritten in the
//   context: ~15-20 instructions per word. A reversed load followed by a reversed store is
//   a plain copy, so here it is a memcpy.
//
// WHY IT IS BIT-IDENTICAL
//   Only integers are involved. The original PowerPC (read instruction by instruction):
//
//     r29 = r6 - 4; r4 = [r3+0]
//     loop:   z = cntlzd(mask); r9 = [r3+4]; r28 = z + r5; r29 += z*4; mask <<= z
//             n = cntlzd(~mask)                                 // consecutive 1 bits, 1..64
//             if (r4 + n*4 < r9, unsigned):                     // fits in the ring
//                 [r4+4] = ((n-1) << 16) | r28; r4 += 4          // header
//                 n times: r29 += 4; r4 += 4; [r4] = [r29]       // word copy
//                 mask <<= n (bitwise: 64 shifts leave 0)
//             else: r4 = sub_825A29E8(r3, r4, r28, r29, n, 1); r29 += n*4; mask <<= n
//             r5 = r28 + n
//             repeat while mask != 0
//     [r3+0] = r4
//
//   Note: the loop runs once even if the mask arrives as 0, and in that case it would copy
//   ~2^32 words. The callers never do that, but to be exact in every case, with mask 0 the
//   original is called. The ring-full path is also left to the game (sub_825A29E8), with the
//   same registers and the same stack frame.
//
// HOW TO CHECK IT
//   The "[d3d_registros]" log line (every 10 s): calls, copied words and how many times the
//   game's path was taken. If something looked wrong, nfsmw_d3d_registros_nativo = false
//   restores the original.
//
// At the end of the file: FlushState with a single marker packet (phase 2 of the Direct3D-level renderer,
// cvar nfsmw_d3d_marcador) and the counter for the ring-full path (sub_825A29E8).

#include "nfsmw_store_cards.h"
#include "nfsmw_nativo_ganchos.h"

#include <rex/cvar.h>
#include <rex/hook.h>

#include <rex/platform.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <type_traits>  // std::conditional_t in SetTextureNativo

REXCVAR_DEFINE_BOOL(nfsmw_d3d_registros_nativo, true, "NFSMW",
                    "Volcado de registros cambiados del D3D del juego (sub_825A2AA0) en nativo: una copia "
                    "en vez de ~15-20 instrucciones por palabra. Resultado identico bit a bit")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_BOOL(nfsmw_d3d_registros_nativo, true, "NFSMW",
                    "Volcado de registros cambiados del D3D del juego (sub_825A2AA0) en nativo: una copia "
                    "en vez de ~15-20 instrucciones por palabra. Resultado identico bit a bit")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {

// Same as REX_PHYS_HOST_OFFSET in nfsmw_pch.h: on Win32 physical addresses are 0x1000 higher.
inline uint32_t Desplazamiento(uint32_t direccion) {
#if REX_PLATFORM_WIN32
  return direccion >= 0xE0000000u ? 0x1000u : 0u;
#else
  (void)direccion;
  return 0u;
#endif
}
inline uint8_t* Puntero(uint8_t* base, uint32_t direccion) {
  return base + direccion + Desplazamiento(direccion);
}
inline uint32_t Leer32(uint8_t* base, uint32_t direccion) {
  uint32_t v;
  std::memcpy(&v, Puntero(base, direccion), 4);
  return __builtin_bswap32(v);
}
inline void Escribir32(uint8_t* base, uint32_t direccion, uint32_t valor) {
  valor = __builtin_bswap32(valor);
  std::memcpy(Puntero(base, direccion), &valor, 4);
  NFSMW_STORE_CARDS_HOST(Puntero(base, direccion), 4);
}

// Copies n 32-bit words as they are (no swapping: swapping on read and on write cancels out). If the
// run crossed the 0xE0000000 boundary (where the offset changes on Win32), word by word.
inline void CopiarPalabras(uint8_t* base, uint32_t destino, uint32_t origen, uint32_t n) {
  const uint32_t bytes = n * 4;
  const bool cruza = Desplazamiento(destino) != Desplazamiento(destino + bytes - 1) ||
                     Desplazamiento(origen) != Desplazamiento(origen + bytes - 1);
  if (!cruza) {
    std::memmove(Puntero(base, destino), Puntero(base, origen), bytes);
    NFSMW_STORE_CARDS_HOST(Puntero(base, destino), bytes);
    return;
  }
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t v;
    std::memcpy(&v, Puntero(base, origen + i * 4), 4);
    std::memcpy(Puntero(base, destino + i * 4), &v, 4);
    NFSMW_STORE_CARDS_HOST(Puntero(base, destino + i * 4), 4);
  }
}

// Report counters. Written by the game thread that draws; no read-modify-write atomics (on the A57
// each fetch_add is an ldxr/stxr loop).
std::atomic<uint64_t> g_llamadas{0};
std::atomic<uint64_t> g_palabras{0};
std::atomic<uint64_t> g_lentos{0};
std::atomic<int64_t> g_siguiente_ms{0};

template <typename T>
inline void Sumar(std::atomic<T>& c, T n) {
  c.store(c.load(std::memory_order_relaxed) + n, std::memory_order_relaxed);
}

void Informe() {
  const int64_t ahora = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now().time_since_epoch())
                            .count();
  const int64_t siguiente = g_siguiente_ms.load(std::memory_order_relaxed);
  if (ahora < siguiente) {
    return;
  }
  g_siguiente_ms.store(ahora + 10000, std::memory_order_relaxed);
  if (siguiente == 0) {
    REXLOG_INFO("[d3d_registros] volcado de registros del D3D en nativo (sub_825A2AA0)");
    return;
  }
  const uint64_t llamadas = g_llamadas.exchange(0, std::memory_order_relaxed);
  const uint64_t palabras = g_palabras.exchange(0, std::memory_order_relaxed);
  NFSMW_INFORME_DIFERIDO("[d3d_registros] ultimos 10 s: {} llamadas, {} palabras copiadas ({:.1f} por llamada), {} por el "
              "camino del juego (anillo lleno o mascara 0)",
              llamadas, palabras, llamadas ? double(palabras) / double(llamadas) : 0.0,
              g_lentos.exchange(0, std::memory_order_relaxed));
}

}  // namespace

REX_EXTERN(__imp__sub_825A2AA0);
extern "C" REX_FUNC(sub_825A29E8);  // hooked in this file: with RENUT_FIXED_CTX, REX_EXTERN would declare the gate object

REX_HOOK_RAW(sub_825A2AA0) {
  // (A byte read once, not a static local with a guard: that was an ldar at each call.)
  static int8_t activo_leido = -1;
  if (activo_leido < 0) [[unlikely]]
    activo_leido = REXCVAR_GET(nfsmw_d3d_registros_nativo) ? 1 : 0;
  const bool activo = activo_leido > 0;
  uint64_t mascara = ctx.r4.u64;
  // Phase 1 of the Direct3D-level renderer. Register base_registro + i comes from r6 + 4 * i.
  nfsmw::nativo::AprenderGrupoEspejo(ctx.r5.u32, mascara, ctx.r6.u32 - ctx.r3.u32);
  if (!activo || mascara == 0) {
    if (activo) {
      Sumar(g_lentos, uint64_t(1));
    }
    __imp__sub_825A2AA0(ctx, base);
    return;
  }

  const uint32_t dispositivo = ctx.r3.u32;
  uint32_t registro = ctx.r5.u32;      // r5
  uint32_t origen = ctx.r6.u32 - 4;    // r29
  uint32_t escritura = Leer32(base, dispositivo + 0);  // r4
  uint64_t copiadas = 0;
  uint32_t r3_final = dispositivo;  // the original leaves in r3 what the last slow call returned

  do {
    const uint32_t z = uint32_t(__builtin_clzll(mascara));  // mascara != 0 here
    const uint32_t fin = Leer32(base, dispositivo + 4);  // r9, reread on every iteration
    const uint32_t r = z + registro;                          // r28
    origen += z * 4;
    mascara <<= z;                                            // z <= 63
    const uint64_t invertida = ~mascara;
    const uint32_t n = invertida ? uint32_t(__builtin_clzll(invertida)) : 64u;  // r30, 1..64
    if (uint32_t(escritura + n * 4) < fin) {
      Escribir32(base, escritura + 4, ((n - 1) << 16) | r);
      CopiarPalabras(base, escritura + 8, origen + 4, n);
      escritura += 4 + n * 4;
      copiadas += n;
    } else {
      // Ring full: the game handles it, like the original (r3..r8 and its 144-byte frame).
      Sumar(g_lentos, uint64_t(1));
      const uint32_t pila = ctx.r1.u32;
      ctx.r1.u64 = pila - 144;
      Escribir32(base, pila - 144, pila);
      ctx.r3.u64 = dispositivo;
      ctx.r4.u64 = escritura;
      ctx.r5.u64 = r;
      ctx.r6.u64 = origen;
      ctx.r7.u64 = n;
      ctx.r8.u64 = 1;
      ctx.lr = 0x825A2B0C;  // the one of "bl 0x825a29e8" at 0x825A2B08
      sub_825A29E8(ctx, base);
      ctx.r1.u64 = pila;
      escritura = ctx.r3.u32;
      r3_final = ctx.r3.u32;
    }
    origen += n * 4;
    mascara = n >= 64 ? 0 : (mascara << n);
    registro = r + n;
  } while (mascara != 0);

  Escribir32(base, dispositivo + 0, escritura);
  ctx.r3.u64 = r3_final;
  ctx.r4.u64 = escritura;
  ctx.r5.u64 = registro;

  Sumar(g_llamadas, uint64_t(1));
  Sumar(g_palabras, copiadas);
  if ((g_llamadas.load(std::memory_order_relaxed) & 1023) == 0) {
    Informe();
  }
}
