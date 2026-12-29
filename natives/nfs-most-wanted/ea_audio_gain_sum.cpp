// From nfsmw-nx (github.com/StevensND/nfsmw-nx at b76b62c37, GPL-3.0), app/src/nfsmw/nfsmw_audio_suma.cpp, the parts
// named here. Reference code of the natives library, not built: see natives/README.md. Port 1163 (2026-12-26). Need for
// Speed: Most Wanted, XDK 2.0.2135 (also Ridge Racer 6's and Zuma's). EA's sound engine: dst += src * gain, 825FDFB0
// (with the helpers of ea_audio_resamplers.cpp; r3 = samples, r5 = source, r6 = destination, f1 = gain). Another thing
// the port found in this mixer (825E3E28): it times its own thread, and throws out the voices of low priority when it
// looks slow, which the console's own hardware thread never did (the engine's sound falls silent here).

// nfsmw - gain-scaled sum of the sound engine in native code (sub_825FDFB0)
//
// sub_825DCED8 mixes each source into its channels by calling through the pointer at 0x82A2B1C8, which in the
// measured race always points to sub_825FDFB0 (46,725 out of 46,725 calls). It is a leaf:
//   dst[i] = dst[i] + src[i] * g        for i < n
// with n in r3, the source in r5, the destination in r6 and the gain g in f1, in blocks of 4 samples plus a
// remainder. Each sample reads the source, reads the destination, does an fmadds
// (double(float(std::fma(src, g, dst)))) and stores the destination, in that order. The native code does the
// same sample by sample, so the result is bit-identical even if the source and the destination overlap. Only
// volatile registers change (r4, r7-r11, f0, f2-f13, cr6); r3 and f1 stay the same.
//
// nfsmw_audio_suma_nativa: 0 = recompiled; 1 = native (default); 2 = validate: runs the recompiled code, saves
// the destination, undoes it, runs the native code, compares and keeps the recompiled result. A summary is
// logged every 10 s.

#include "nfsmw_store_cards.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include "nfsmw_informe_diferido.h"  // deferred reports

// The sum in native code, sample by sample and in the same order as the recompiled code.
void Nativo(uint8_t* base, int32_t n, uint32_t origen, uint32_t destino, double g) {
  if (n <= 0) {
    return;
  }
  const uint64_t bytes = uint64_t(n) * 4;
  // Below 0xE0000000 the host address is base + address on both platforms: it advances 4 bytes at a time.
  if (uint64_t(origen) + bytes <= 0xE0000000ull && uint64_t(destino) + bytes <= 0xE0000000ull) {
    const uint8_t* po = Dir(base, origen);
    uint8_t* pd = Dir(base, destino);
    for (int32_t i = 0; i < n; ++i) {
      uint32_t o;
      uint32_t d;
      std::memcpy(&o, po + size_t(i) * 4, 4);
      std::memcpy(&d, pd + size_t(i) * 4, 4);
      const float fo = std::bit_cast<float>(__builtin_bswap32(o));
      const float fd = std::bit_cast<float>(__builtin_bswap32(d));
      const uint32_t r = __builtin_bswap32(std::bit_cast<uint32_t>(float(std::fma(double(fo), g, double(fd)))));
      std::memcpy(pd + size_t(i) * 4, &r, 4);
    }
    NFSMW_STORE_CARDS_GUEST(destino, bytes);
    return;
  }
  for (int32_t i = 0; i < n; ++i) {
    const float fo = LeerFloat(base, origen + uint32_t(i) * 4);
    const uint32_t dir_d = destino + uint32_t(i) * 4;
    const float fd = LeerFloat(base, dir_d);
    EscribirFloat(base, dir_d, float(std::fma(double(fo), g, double(fd))));
  }
}
