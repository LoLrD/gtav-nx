#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/ppc.h>
#include <rex/system/xthread.h>

#include "gtav_frame_log.h"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>

#if !REX_PLATFORM_SWITCH
#include <execinfo.h>
#endif

REXCVAR_DEFINE_BOOL(gtav_watch_sound_pool, false, "GTAV",
                    "Diagnostics: check the sound pool's slot allocation (sub_831DD310) and release (sub_831DD3F0): two "
                    "threads in one bucket at once, a slot released while free or handed out while in use, and the "
                    "allocation's own asserts (bucket, size), each logged with the host stack (\"[sound-pool]\")")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(gtav_watch_sound_pool_writes, false, "GTAV",
                    "Diagnostics with gtav_watch_sound_pool: a released slot's bytes are copied aside (the game's memory "
                    "is left as it is), and before the slot is handed out again any byte that differs from the copy is "
                    "logged (a write after the release) with the class (table of methods) the slot held")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {

constexpr uint32_t kBuckets = 256;
constexpr uint32_t kBucketBytes = 12064;
constexpr uint32_t kLogged = 48;

std::atomic<uint32_t> g_pool{0};
std::array<std::atomic<rex::system::XThread*>, kBuckets> g_owner{};
std::array<std::atomic<uint64_t>, kBuckets * 4> g_used{};
std::atomic<uint32_t> g_logged{0};
std::atomic<uint64_t> g_allocs{0}, g_frees{0}, g_overlaps{0}, g_double_frees{0}, g_double_allocs{0}, g_asserts{0},
    g_bad_frees{0};
std::atomic<int64_t> g_next_report{0};
std::atomic<uint64_t> g_writes_after_free{0};
std::array<std::atomic<uint32_t>, kBuckets * 256> g_freed_class{};
std::array<std::atomic<int64_t>, kBuckets * 256> g_freed_at{};
std::atomic<uint8_t*> g_shadow{nullptr};
std::atomic<uint32_t> g_shadow_buckets{0};
std::atomic<uint64_t> g_watch_ns{0};

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

bool WritesOn() {
  static const bool on = REXCVAR_GET(gtav_watch_sound_pool_writes);
  return on;
}

struct Timed {
  std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
  void Pause() {
    g_watch_ns.fetch_add(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                      std::chrono::steady_clock::now() - start)
                                      .count()),
                         std::memory_order_relaxed);
  }
  void Resume() { start = std::chrono::steady_clock::now(); }
  ~Timed() { Pause(); }
};

uint32_t Load32(const uint8_t* base, uint32_t a) {
  const uint8_t* p = base + a;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

std::string ThreadName(rex::system::XThread* t) {
  return t ? fmt::format("{} ({:08X})", t->name(), t->handle()) : std::string("host");
}

std::string Stack() {
#if REX_PLATFORM_SWITCH
  return {};
#else
  void* frames[24];
  const int n = backtrace(frames, 24);
  char** names = backtrace_symbols(frames, n);
  std::string out;
  for (int i = 2; i < n; ++i) {
    std::string line = names[i];
    const size_t at = line.find(" 0x");
    const size_t symbol = at == std::string::npos ? std::string::npos : line.find(' ', at + 3);
    out += " < " + (symbol == std::string::npos ? line : line.substr(symbol + 1));
  }
  free(names);
  return out;
#endif
}

void Event(std::atomic<uint64_t>& counter, const std::string& what) {
  counter.fetch_add(1, std::memory_order_relaxed);
  if (g_logged.fetch_add(1, std::memory_order_relaxed) < kLogged)
    REXLOG_WARN("[sound-pool] {} on {}:{}", what, ThreadName(rex::system::XThread::GetCurrentThread()), Stack());
}

uint8_t* ShadowOf(uint32_t bucket, uint32_t index, uint32_t slot_size) {
  uint8_t* shadow = g_shadow.load(std::memory_order_acquire);
  if (!shadow || bucket >= g_shadow_buckets.load(std::memory_order_relaxed)) return nullptr;
  return shadow + (size_t(bucket) * 256 + index) * slot_size;
}

void CheckWrites(uint8_t* base, uint32_t pool, uint32_t bucket) {
  const uint32_t b = Load32(base, pool + 48) + bucket * kBucketBytes;
  if (!base[b + 12049]) return;
  const uint32_t index = base[b + 12060], slot_size = Load32(base, pool + 8);
  const uint32_t slot = Load32(base, b + 12052) + index * slot_size;
  const uint32_t cls = g_freed_class[bucket * 256 + index].exchange(0, std::memory_order_acq_rel);
  const uint8_t* shadow = ShadowOf(bucket, index, slot_size);
  if (!cls || !shadow || std::memcmp(base + slot, shadow, slot_size) == 0) return;
  uint32_t changed = 0, first = 0;
  std::string bytes;
  for (uint32_t o = 0; o < slot_size; ++o) {
    if (base[slot + o] == shadow[o]) continue;
    if (!changed++) first = o;
    if (bytes.size() < 200) bytes += fmt::format(" +{}:{:02X}>{:02X}", o, shadow[o], base[slot + o]);
  }
  if (changed)
    Event(g_writes_after_free,
          fmt::format("slot {} of bucket {} ({:08X}, class {:08X}, released {} ms ago): {} bytes written after the "
                      "release, first at +{}:{}",
                      index, bucket, slot, cls, NowMs() - g_freed_at[bucket * 256 + index].load(), changed, first,
                      bytes));
}

void Report() {
  const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
                          std::chrono::steady_clock::now().time_since_epoch())
                          .count();
  int64_t next = g_next_report.load(std::memory_order_relaxed);
  if (now < next || !g_next_report.compare_exchange_strong(next, now + 60)) return;
  REXLOG_INFO("[sound-pool] so far: {} allocations, {} releases; {} times two threads in one bucket, {} releases of a "
              "free slot, {} slots handed out in use, {} bad releases, {} allocation asserts, {} slots written after "
              "their release; the watch took {:.3f} ms a second",
              g_allocs.load(), g_frees.load(), g_overlaps.load(), g_double_frees.load(), g_double_allocs.load(),
              g_bad_frees.load(), g_asserts.load(), g_writes_after_free.load(),
              double(g_watch_ns.exchange(0)) / 1e6 / 60.0);
}

struct BucketScope {
  uint32_t bucket;
  rex::system::XThread* self;
  rex::system::XThread* before;
  BucketScope(uint32_t b, const char* what) : bucket(b), self(rex::system::XThread::GetCurrentThread()) {
    before = g_owner[bucket].exchange(self, std::memory_order_acq_rel);
    if (before && before != self)
      Event(g_overlaps, fmt::format("{} in bucket {} while {} is inside it", what, bucket, ThreadName(before)));
  }
  ~BucketScope() {
    rex::system::XThread* expected = self;
    g_owner[bucket].compare_exchange_strong(expected, before == self ? self : nullptr, std::memory_order_acq_rel);
  }
};

void LogLayout(const uint8_t* base, uint32_t pool) {
  const uint32_t buckets = Load32(base, pool + 16), slot_size = Load32(base, pool + 8), table = Load32(base, pool + 48);
  uint32_t low = 0xFFFFFFFFu, high = 0;
  for (uint32_t b = 0; b < buckets && b < kBuckets; ++b) {
    const uint32_t first = Load32(base, table + b * kBucketBytes + 12052);
    low = std::min(low, first);
    high = std::max(high, first + 256 * slot_size);
  }
  REXLOG_INFO("[sound-pool] pool {:08X}: {} buckets of {} bytes at {:08X}, slots of {} bytes between {:08X} and {:08X}",
              pool, buckets, kBucketBytes, table, slot_size, low, high);
  if (WritesOn() && buckets && slot_size) {
    const uint32_t kept = std::min(buckets, kBuckets);
    g_shadow_buckets.store(kept, std::memory_order_relaxed);
    g_shadow.store(new uint8_t[size_t(kept) * 256 * slot_size](), std::memory_order_release);
  }
}

bool Watched(const uint8_t* base, uint32_t pool) {
  uint32_t first = 0;
  if (g_pool.compare_exchange_strong(first, pool)) {
    LogLayout(base, pool);
    return true;
  }
  return first == pool;
}

}  // namespace

REX_EXTERN(__imp__sub_831DD310);
REX_HOOK_RAW(sub_831DD310) {
  static const bool on = REXCVAR_GET(gtav_watch_sound_pool);
  const uint32_t pool = ctx.r3.u32, size = ctx.r4.u32, bucket = ctx.r5.u32;
  gtav::g_sound_slots.fetch_add(1, std::memory_order_relaxed);
  if (!on || !Watched(base, pool)) {
    __imp__sub_831DD310(ctx, base);
    return;
  }
  Timed timed;
  const uint32_t buckets = Load32(base, pool + 16), slot_size = Load32(base, pool + 8);
  if (bucket >= buckets || size > slot_size || bucket >= kBuckets) {
    Event(g_asserts, fmt::format("allocation of {} bytes (slot {}) in bucket {} of {}", size, slot_size, bucket,
                                 buckets));
    timed.Pause();
    __imp__sub_831DD310(ctx, base);
    timed.Resume();
    return;
  }
  BucketScope scope(bucket, "an allocation");
  if (WritesOn()) CheckWrites(base, pool, bucket);
  timed.Pause();
  __imp__sub_831DD310(ctx, base);
  timed.Resume();
  g_allocs.fetch_add(1, std::memory_order_relaxed);
  const uint32_t slot = ctx.r3.u32;
  if (slot) {
    const uint32_t first = Load32(base, Load32(base, pool + 48) + bucket * kBucketBytes + 12052);
    const uint32_t index = (slot - first) / slot_size;
    const uint64_t bit = uint64_t(1) << (index & 63);
    if (index < 256 && (g_used[bucket * 4 + index / 64].fetch_or(bit, std::memory_order_acq_rel) & bit))
      Event(g_double_allocs, fmt::format("slot {} of bucket {} ({:08X}) handed out while in use", index, bucket, slot));
  }
  Report();
}

REX_EXTERN(__imp__sub_831DD3F0);
REX_HOOK_RAW(sub_831DD3F0) {
  static const bool on = REXCVAR_GET(gtav_watch_sound_pool);
  const uint32_t pool = ctx.r3.u32, slot = ctx.r4.u32, bucket = ctx.r5.u32;
  if (!on || !Watched(base, pool)) {
    __imp__sub_831DD3F0(ctx, base);
    return;
  }
  Timed timed;
  const uint32_t buckets = Load32(base, pool + 16), slot_size = Load32(base, pool + 8);
  if (bucket >= buckets || bucket >= kBuckets || !slot_size) {
    Event(g_bad_frees, fmt::format("release of {:08X} in bucket {} of {}", slot, bucket, buckets));
    timed.Pause();
    __imp__sub_831DD3F0(ctx, base);
    timed.Resume();
    return;
  }
  const uint32_t first = Load32(base, Load32(base, pool + 48) + bucket * kBucketBytes + 12052);
  const uint32_t index = (slot - first) / slot_size;
  BucketScope scope(bucket, "a release");
  const bool slot_ok = slot >= first && index < 256 && (slot - first) % slot_size == 0;
  const uint32_t cls = slot_ok ? Load32(base, slot) : 0;
  if (!slot_ok) {
    Event(g_bad_frees, fmt::format("release of {:08X}, not a slot of bucket {} (first {:08X}, {} bytes)", slot, bucket,
                                   first, slot_size));
  } else {
    const uint64_t bit = uint64_t(1) << (index & 63);
    if (!(g_used[bucket * 4 + index / 64].fetch_and(~bit, std::memory_order_acq_rel) & bit))
      Event(g_double_frees, fmt::format("slot {} of bucket {} ({:08X}) released while free", index, bucket, slot));
  }
  timed.Pause();
  __imp__sub_831DD3F0(ctx, base);
  timed.Resume();
  g_frees.fetch_add(1, std::memory_order_relaxed);
  if (slot_ok && WritesOn()) {
    if (uint8_t* shadow = ShadowOf(bucket, index, slot_size)) {
      std::memcpy(shadow, base + slot, slot_size);
      g_freed_at[bucket * 256 + index].store(NowMs(), std::memory_order_relaxed);
      g_freed_class[bucket * 256 + index].store(cls ? cls : 1, std::memory_order_release);
    }
  }
}
