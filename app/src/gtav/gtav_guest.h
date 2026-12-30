#pragma once

#include "gtav_cards.h"

#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

namespace gtav::guest {

#if REX_PLATFORM_WIN32 || (REX_PLATFORM_MAC && REX_ARCH_ARM64)
constexpr uint32_t kHighOffset = 0x1000;
#else
constexpr uint32_t kHighOffset = 0;
#endif

constexpr uint32_t kMarkedFrom = 0x7EFFF000u;

inline uint8_t* Host(uint8_t* base, uint32_t a) {
  return base + a + (kHighOffset && a >= 0xE0000000u ? kHighOffset : 0u);
}

inline uint32_t Get(const void* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}

inline void Put(void* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

inline uint32_t Get16(const uint8_t* p) { return uint32_t(p[0]) << 8 | p[1]; }

inline void Put16(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 8);
  p[1] = uint8_t(v);
}

inline void Mark(uint8_t* base, uint32_t at, uint32_t size) {
  if (at >= kMarkedFrom) MarkCards(base, at, size);
}

constexpr uint32_t kTargets = 4096;
inline std::array<std::atomic<uint64_t>, kTargets> g_targets{};

inline uint32_t TargetPlace(uint32_t guest) { return ((guest >> 2) ^ (guest >> 12)) & (kTargets - 1); }

inline void NearTargets(PPCContext&, uint8_t*) {}

inline intptr_t TargetsFrom() { return reinterpret_cast<intptr_t>(&NearTargets); }

[[gnu::noinline]] inline PPCFunc* FindTarget(uint32_t guest) {
  static PPCFunc* const missing = rex::runtime::ResolveIndirectFunction(0);
  PPCFunc* const function = rex::runtime::ResolveIndirectFunction(guest);
  const intptr_t offset = reinterpret_cast<intptr_t>(function) - TargetsFrom();
  if (function != missing && offset == int32_t(offset))
    g_targets[TargetPlace(guest)].store(uint64_t(uint32_t(offset)) << 32 | (guest + 1), std::memory_order_relaxed);
  return function;
}

inline void CallGuest(PPCContext& ctx, uint8_t* base, uint32_t guest) {
  const uint64_t target = g_targets[TargetPlace(guest)].load(std::memory_order_relaxed);
  PPCFunc* const function = uint32_t(target) == guest + 1
                                ? reinterpret_cast<PPCFunc*>(TargetsFrom() + (int64_t(target) >> 32))
                                : FindTarget(guest);
  rex::ppc::CallGuest(function, ctx, base);
}

struct Plain {
  static constexpr bool kStops = false;
  [[gnu::always_inline]] void Code(const uint8_t*) {}
  [[gnu::always_inline]] void Read(const uint8_t*) {}
  [[gnu::always_inline]] void Write(uint8_t*, uint32_t) {}
  [[gnu::always_inline]] void Call(uint32_t) {}
};

struct Undo {
  static constexpr bool kStops = true;
  struct Entry {
    uint8_t* at;
    uint32_t size;
    std::array<uint8_t, 12> old;
  };
  std::vector<Entry> entries;

  void Code(const uint8_t*) {}
  void Read(const uint8_t*) {}
  void Write(uint8_t* p, uint32_t size) {
    Entry& e = entries.emplace_back(Entry{p, size, {}});
    std::memcpy(e.old.data(), p, size);
  }
  void Call(uint32_t) {}
  void Restore() {
    for (auto e = entries.rbegin(); e != entries.rend(); ++e) std::memcpy(e->at, e->old.data(), e->size);
    entries.clear();
  }
};

}  // namespace gtav::guest
