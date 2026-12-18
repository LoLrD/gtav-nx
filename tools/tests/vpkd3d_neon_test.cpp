#include <cstdint>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <thread>
#include <vector>

union PPCRegister {
  int8_t s8;
  uint8_t u8;
  int16_t s16;
  uint16_t u16;
  int32_t s32;
  uint32_t u32;
  int64_t s64;
  uint64_t u64;
  float f32;
  double f64;
};
union PPCVRegister {
  float f32[4];
  uint32_t u32[4];
  uint16_t u16[8];
  uint8_t u8[16];
};

#include VPKD3D_MACROS

#define REF_LANE(dst, src, s, d)                                                                                        \
  temp.u32 = (src.u32[s] & 0x7FFFFFFF);                                                                                 \
  vTemp.u8[0] = (temp.f32 != temp.f32) || (temp.f32 > 65504.0f) ? 0xFF : ((src.u32[s] & 0x7f800000) >> 23);           \
  temp.u16 = vTemp.u8[0] != 0xFF ? ((src.u32[s] & 0x7FE000) >> 13) : 0x0;                                              \
  dst.u16[d] = vTemp.u8[0] != 0xFF ? (vTemp.u8[0] > 0x70 ? (((vTemp.u8[0] - 0x70) << 10) + temp.u16)                  \
                                                         : (0x71 - vTemp.u8[0] > 31 ? 0x0 : ((0x400 + temp.u16) >> (0x71 - vTemp.u8[0])))) \
                                     : 0x7FFF;                                                                          \
  dst.u16[d] |= ((src.u32[s] & 0x80000000) >> 16);

__attribute__((noinline)) static void Reference(PPCVRegister& dst, const PPCVRegister& src, int first, PPCRegister& temp,
                                                PPCVRegister& vTemp) {
  REF_LANE(dst, src, 3, first + 3)
  REF_LANE(dst, src, 2, first + 2)
  REF_LANE(dst, src, 1, first + 1)
  REF_LANE(dst, src, 0, first + 0)
}

__attribute__((noinline)) static void Neon(PPCVRegister& dst, const PPCVRegister& src, int first, PPCRegister& temp,
                                           PPCVRegister& vTemp) {
  REX_VPKD3D_F16_4(dst, src, first, temp, vTemp);
}

static void SetFlush(bool on) {
  uint64_t fpcr;
  __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
  fpcr = on ? (fpcr | (1ull << 24)) : (fpcr & ~(1ull << 24));
  __asm__ volatile("msr fpcr, %0" ::"r"(fpcr));
}

int main() {
  std::atomic<uint64_t> bad{0};
  std::atomic<uint64_t> done{0};
  for (int flush = 0; flush < 2; ++flush) {
    const unsigned workers = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (unsigned w = 0; w < workers; ++w) {
      pool.emplace_back([&, w, flush] {
        SetFlush(flush != 0);
        const uint64_t chunk = (1ull << 30) / workers + 1;
        const uint64_t lo = uint64_t(w) * chunk, hi = std::min<uint64_t>(lo + chunk, 1ull << 30);
        uint64_t local_bad = 0;
        for (uint64_t q = lo; q < hi; ++q) {
          PPCVRegister src;
          for (int k = 0; k < 4; ++k) src.u32[k] = uint32_t(q * 4 + uint64_t((k + q) & 3));
          const int first = int(q % 3) * 2;
          PPCVRegister d1, d2, t1, t2;
          for (int k = 0; k < 16; ++k) d1.u8[k] = d2.u8[k] = t1.u8[k] = t2.u8[k] = uint8_t(q * 7 + k * 13);
          PPCRegister p1, p2;
          p1.u64 = p2.u64 = q * 0x9E3779B97F4A7C15ull;
          Reference(d1, src, first, p1, t1);
          Neon(d2, src, first, p2, t2);
          if (std::memcmp(&d1, &d2, 16) || p1.u64 != p2.u64 || std::memcmp(&t1, &t2, 16)) {
            if (++local_bad <= 4)
              std::printf("MISMATCH flush=%d src=%08X %08X %08X %08X first=%d\n", flush, src.u32[0], src.u32[1],
                          src.u32[2], src.u32[3], first);
          }
        }
        bad += local_bad;
        done += hi - lo;
      });
    }
    for (auto& t : pool) t.join();
  }
  std::printf("vpkd3d_neon_test: %llu packs (every 32-bit input once per flush mode, lanes rotated), %llu mismatches\n",
              (unsigned long long)done.load(), (unsigned long long)bad.load());
  return bad.load() ? 1 : 0;
}
