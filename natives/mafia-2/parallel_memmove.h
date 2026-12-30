// From mf2_nx (github.com/recomp-nx/mf2_nx at 03cb099df, GPL-3.0), app/src/cpu/mf2_parallel_memmove.h and
// app/src/cpu/mf2_parallel_memmove.cpp. Reference code of the natives library, not built: see natives/README.md. Port
// 1163 (2026-12-26). Mafia II (title 545407E6), Mafia2_ReleaseDLL.xex of title update 4, XDK 2.0.9328, image at
// 88000000. Host code, for a game that moves tens of megabytes at once (Mafia II's heap compaction moves 26-46 MB in a
// frame): a memmove with overlapping ranges cut into pieces that several cores do at once.
#pragma once

// mf2 (2026-11-06): memmove of a large range in parts that can run on several cores at once, with memmove's
// result also when the ranges overlap.
//
// Why: the game's heap compaction (sub_8279AB20 -> sub_8279A0B8, cpu/mf2_mover_diag.cpp) moves 26-46 MB in one
// main-thread frame at an area entry and in the later bursts; run 49a8a667: 190 memmoves, 134 of them overlapping,
// 27.1 ms on one core (memory-bound, ~2.5 GB/s).
//
// The range is cut into 'parts' pieces of c bytes (the last one takes the rest). Without overlap every piece is a plain
// copy. With overlap at distance t (t = |dst - src|, required here: t <= c / 2):
//   down (dst < src): piece k writes [src + kc - t, src + (k+1)c - t), so it overwrites the LAST t bytes of piece k-1's
//     source, and nothing else of another piece. Those t bytes of every piece but the last are saved first (one pass,
//     P * t bytes). Piece k then moves its first c - t bytes (memmove: its own overlap) and copies its saved tail after
//     them; the last piece moves all of its bytes.
//   up (dst > src): the mirror image: piece k overwrites the FIRST t bytes of piece k+1's source. Those of every piece
//     but the first are saved; piece k moves its last c - t bytes, then copies its saved head before them; the first
//     piece moves all of its bytes.
// Within a piece the order is fixed (the move, then the saved bytes: they land where the move read). Two pieces never
// touch the same byte after the saving pass, so they may run in any order or at once (tools/native_tests/
// parallel_memmove_test.cpp: against memmove, every shape, pieces in random orders and on threads).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace mf2::parallel_memmove {

// true when n bytes at distance t can be cut into 'parts' pieces this way (else one memmove).
inline bool Splittable(size_t t, size_t n, uint32_t parts) {
  if (parts < 2 || n < parts * size_t(2))
    return false;
  return t >= n || t <= (n / parts) / 2;
}

// run(count, piece): calls piece(i) once for each i < count, in any order, possibly at once; returns when all are done.
// 'saved' is scratch (resized here).
template <class Run>
void Move(uint8_t *dst, const uint8_t *src_c, size_t n, uint32_t parts, std::vector<uint8_t> &saved, Run &&run) {
  uint8_t *src = const_cast<uint8_t *>(src_c);
  if (dst == src || n == 0)
    return;
  const size_t t = dst > src ? size_t(dst - src) : size_t(src - dst);
  if (!Splittable(t, n, parts)) {
    std::memmove(dst, src, n);
    return;
  }
  const size_t c = n / parts;
  auto begin = [&](uint32_t k) { return size_t(k) * c; };
  auto size = [&](uint32_t k) { return k + 1 == parts ? n - begin(k) : c; };
  if (t >= n) {  // no overlap
    run(parts, [&](uint32_t k) { std::memcpy(dst + begin(k), src + begin(k), size(k)); });
    return;
  }
  saved.resize(size_t(parts) * t);
  if (dst < src) {
    // The last t bytes of each piece but the last.
    for (uint32_t k = 0; k + 1 < parts; ++k)
      std::memcpy(saved.data() + size_t(k) * t, src + begin(k) + size(k) - t, t);
    run(parts, [&](uint32_t k) {
      if (k + 1 == parts) {
        std::memmove(dst + begin(k), src + begin(k), size(k));
        return;
      }
      std::memmove(dst + begin(k), src + begin(k), size(k) - t);
      std::memcpy(dst + begin(k) + size(k) - t, saved.data() + size_t(k) * t, t);
    });
  } else {
    // The first t bytes of each piece but the first.
    for (uint32_t k = 1; k < parts; ++k)
      std::memcpy(saved.data() + size_t(k) * t, src + begin(k), t);
    run(parts, [&](uint32_t k) {
      if (k == 0) {
        std::memmove(dst, src, size(0));
        return;
      }
      std::memmove(dst + begin(k) + t, src + begin(k) + t, size(k) - t);
      std::memcpy(dst + begin(k), saved.data() + size_t(k) * t, t);
    });
  }
}

// mf2_parallel_memmove.cpp: a move of kLargeBytes or more done this way by the caller and two copy threads, in
// pieces of about kPieceBytes. false: not done (too small, a shape this cannot cut, another large move running): the
// caller's own memmove then.
constexpr size_t kLargeBytes = 8u << 20;
constexpr size_t kPieceBytes = 2u << 20;
bool Large(uint8_t *dst, const uint8_t *src, size_t n);

}  // namespace mf2::parallel_memmove

// mf2 (2026-11-06): two copy threads for the game's large memmoves (mf2_parallel_memmove.h), the caller
// taking part. The pieces are pulled in turn, so a copy thread that wakes late or not at all only does fewer of them;
// the caller waits only for the pieces a copy thread already took.
//
// Cores 1 and 2 at 0x2C (the render thread's priority, above the game's 0x3B): seen16 had a helper at the game's 0x3B
// lose its core to a game thread of the same priority mid-run (Horizon's 10 ms turns) and hold the run's end. They
// only run while a move is being made; otherwise they sleep on a condition variable. Pieces of about 2 MB.
#include "mf2_parallel_memmove.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>

#if defined(__SWITCH__)
#include <rex/logging.h>

#include "me/me_platform_compat.h"
#include "renut_engine/gpu/mf2_renut_tuning.h"
#else
#include <thread>  // the PC test (tools/native_tests/parallel_memmove_test.cpp)
#endif

namespace mf2::parallel_memmove {
namespace {

class CopyThreads {
 public:
  // piece(i) for each i < count; the caller does its share.
  void Run(uint32_t count, const std::function<void(uint32_t)> &piece) {
    Start();
    std::atomic<uint32_t> next{0};
    const std::function<void()> work = [&] {
      for (uint32_t i; (i = next.fetch_add(1, std::memory_order_relaxed)) < count;)
        piece(i);
    };
    {
      std::lock_guard lock(mutex_);
      work_ = &work;
      busy_ = 0;
      active_ = true;
      ++generation_;
    }
    wake_.notify_all();
    work();
    std::unique_lock lock(mutex_);
    active_ = false;
    done_.wait(lock, [this] { return busy_ == 0; });
    work_ = nullptr;
  }

 private:
  void Start() {
    if (started_)
      return;
    started_ = true;
#if defined(__SWITCH__)
    mf2::renut_gpu::StartLongLivedThread([] { Instance().Loop(1); }, 64 << 10);
    mf2::renut_gpu::StartLongLivedThread([] { Instance().Loop(2); }, 64 << 10);
#else
    std::thread([] { Instance().Loop(1); }).detach();
    std::thread([] { Instance().Loop(2); }).detach();
#endif
  }

  void Loop(int core) {
#if defined(__SWITCH__)
    const bool priority_ok = RexSwitchSetCurrentThreadPriorityOk(0x2C);
    const bool core_ok = RexSwitchPinCurrentThreadToCore(core);
    REXLOG_INFO("[memmove] copy thread on core {}{} at priority 0x2C{}", core, core_ok ? "" : " (NOT accepted)",
                priority_ok ? "" : " (NOT accepted)");
#endif
    uint64_t seen = 0;
    for (;;) {
      const std::function<void()> *work;
      {
        std::unique_lock lock(mutex_);
        wake_.wait(lock, [&] { return generation_ != seen; });
        seen = generation_;
        if (!active_)
          continue;  // that run is over
        work = work_;
        ++busy_;
      }
      (*work)();
      {
        std::lock_guard lock(mutex_);
        --busy_;
      }
      done_.notify_all();
    }
  }

 public:
  // Never destroyed: its threads wait on its condition variable until the process ends (a static object's destructor
  // at exit would destroy it under them: the PC test hung at exit that way).
  static CopyThreads &Instance() {
    static CopyThreads *threads = new CopyThreads;
    return *threads;
  }

 private:
  std::mutex mutex_;
  std::condition_variable wake_, done_;
  const std::function<void()> *work_ = nullptr;
  uint32_t busy_ = 0;
  uint64_t generation_ = 0;
  bool active_ = false;
  bool started_ = false;  // the caller's thread only (one caller at a time: Large's lock)
};

std::mutex g_caller;  // one large move at a time (the copy threads serve one)

}  // namespace

bool Large(uint8_t *dst, const uint8_t *src, size_t n) {
  if (n < kLargeBytes || dst == src)
    return false;
  const size_t t = dst > src ? size_t(dst - src) : size_t(src - dst);
  // The saving pass (parts * t bytes, overlapping moves only, on the caller alone) kept under an eighth of the move.
  auto fits = [&](uint32_t p) { return Splittable(t, n, p) && (t >= n || size_t(p) * t <= n / 8); };
  uint32_t parts = uint32_t(std::clamp<size_t>(n / kPieceBytes, 3, 32));
  if (!fits(parts))
    parts = 3;
  if (!fits(parts))
    return false;  // the caller's memmove
  std::unique_lock lock(g_caller, std::try_to_lock);
  if (!lock.owns_lock())
    return false;  // another thread's large move is running: this one alone
  thread_local std::vector<uint8_t> saved;
  Move(dst, src, n, parts, saved, [](uint32_t count, auto &&piece) {
    const std::function<void(uint32_t)> fn = [&](uint32_t i) { piece(i); };
    CopyThreads::Instance().Run(count, fn);
  });
  return true;
}

}  // namespace mf2::parallel_memmove
