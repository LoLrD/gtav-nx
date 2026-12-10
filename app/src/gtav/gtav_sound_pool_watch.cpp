#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/ppc.h>
#include <rex/system/xthread.h>

#include <fmt/format.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

#if !REX_PLATFORM_SWITCH
#include <execinfo.h>
#endif

REXCVAR_DEFINE_BOOL(gtav_watch_sound_pool, false, "GTAV",
                    "Diagnostics: check the sound pool's slot allocation (sub_831DD310) and release (sub_831DD3F0): two "
                    "threads in one bucket at once, a slot released while free or handed out while in use, and the "
                    "allocation's own asserts (bucket, size), each logged with the host stack (\"[sound-pool]\")")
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

void Report() {
  const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
                          std::chrono::steady_clock::now().time_since_epoch())
                          .count();
  int64_t next = g_next_report.load(std::memory_order_relaxed);
  if (now < next || !g_next_report.compare_exchange_strong(next, now + 60)) return;
  REXLOG_INFO("[sound-pool] so far: {} allocations, {} releases; {} times two threads in one bucket, {} releases of a "
              "free slot, {} slots handed out in use, {} bad releases, {} allocation asserts",
              g_allocs.load(), g_frees.load(), g_overlaps.load(), g_double_frees.load(), g_double_allocs.load(),
              g_bad_frees.load(), g_asserts.load());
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

bool Watched(uint32_t pool) {
  uint32_t first = 0;
  return g_pool.compare_exchange_strong(first, pool) || first == pool;
}

}  // namespace

REX_EXTERN(__imp__sub_831DD310);
REX_HOOK_RAW(sub_831DD310) {
  static const bool on = REXCVAR_GET(gtav_watch_sound_pool);
  const uint32_t pool = ctx.r3.u32, size = ctx.r4.u32, bucket = ctx.r5.u32;
  if (!on || !Watched(pool)) {
    __imp__sub_831DD310(ctx, base);
    return;
  }
  const uint32_t buckets = Load32(base, pool + 16), slot_size = Load32(base, pool + 8);
  if (bucket >= buckets || size > slot_size || bucket >= kBuckets) {
    Event(g_asserts, fmt::format("allocation of {} bytes (slot {}) in bucket {} of {}", size, slot_size, bucket,
                                 buckets));
    __imp__sub_831DD310(ctx, base);
    return;
  }
  BucketScope scope(bucket, "an allocation");
  __imp__sub_831DD310(ctx, base);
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
  if (!on || !Watched(pool)) {
    __imp__sub_831DD3F0(ctx, base);
    return;
  }
  const uint32_t buckets = Load32(base, pool + 16), slot_size = Load32(base, pool + 8);
  if (bucket >= buckets || bucket >= kBuckets || !slot_size) {
    Event(g_bad_frees, fmt::format("release of {:08X} in bucket {} of {}", slot, bucket, buckets));
    __imp__sub_831DD3F0(ctx, base);
    return;
  }
  const uint32_t first = Load32(base, Load32(base, pool + 48) + bucket * kBucketBytes + 12052);
  const uint32_t index = (slot - first) / slot_size;
  BucketScope scope(bucket, "a release");
  if (slot < first || index >= 256 || (slot - first) % slot_size) {
    Event(g_bad_frees, fmt::format("release of {:08X}, not a slot of bucket {} (first {:08X}, {} bytes)", slot, bucket,
                                   first, slot_size));
  } else {
    const uint64_t bit = uint64_t(1) << (index & 63);
    if (!(g_used[bucket * 4 + index / 64].fetch_and(~bit, std::memory_order_acq_rel) & bit))
      Event(g_double_frees, fmt::format("slot {} of bucket {} ({:08X}) released while free", index, bucket, slot));
  }
  __imp__sub_831DD3F0(ctx, base);
  g_frees.fetch_add(1, std::memory_order_relaxed);
}
