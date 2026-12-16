/**
 * renut-ultimate (2026-12-14; batch 4 of docs/game-code-ideas.md, ideas 255-257): a semaphore's count and the threads that
 * may have to be told about it in one atomic word, so that a wait that finds a unit, a poll that finds none and a release
 * nobody is waiting for are one compare-and-swap (or one load) each, without the condition's mutex.
 *
 * The low half is the count (0 .. 0x7FFFFFFF), bits 32-47 the number of threads inside a slow section: a Wait() from
 * before it takes the condition's mutex until it returns, and a whole WaitMultiple call that includes the semaphore
 * (PosixConditionBase's SlowEnter / SlowLeave, port 403's for mutants); bits 48-63 the threads in SemaphoreSleepers::Wait,
 * which TryGive refuses for and TryTake does not.
 *  - Nobody in a slow section: the count changes by TryTake and TryGive alone. A give has nobody to wake: a thread that
 *    enters its slow section after it reads the count afterwards (both are changes of this one word, so one of them is
 *    first), and so sees the units given.
 *  - Somebody in a slow section: TryTake and TryGive refuse and the caller takes the mutex. The count is then changed by
 *    TakeLocked / GiveLocked only, under the mutex, so what a thread in its slow section read under the mutex still holds
 *    when it takes (WaitMultiple's "all signalled, then take each").
 * Header only: the kernel's imports (xboxkrnl_threading.cpp) use it without a virtual call; tested by
 * tools/tests/semaphore_word_test.cpp.
 */
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

namespace rex::thread {

enum SemaphoreCounter : unsigned {
  kSemReleaseLocked = 88,
  kSemReleaseBlocked,
  kSemReleaseWake,
  kSemSleep,
  kSemLockedTake,
  kSemNet,
  kSemCounterEnd,
};
uint64_t SemaphoreCount(unsigned id);

class SemaphoreWord {
 public:
  static constexpr uint64_t kSlowOne = 1ull << 32;
  static constexpr uint64_t kSleeperOne = 1ull << 48;
  static constexpr uint32_t kMost = 0x7FFFFFFFu;

  SemaphoreWord(uint32_t count, uint32_t maximum) : word_(count), maximum_(maximum) {}
  SemaphoreWord(const SemaphoreWord&) = delete;
  SemaphoreWord& operator=(const SemaphoreWord&) = delete;

  // One unit, if there is one and nobody is in a slow section.
  [[gnu::always_inline]] inline bool TryTake() {
#if defined(__aarch64__) && defined(__GNUC__) && !defined(REX_SEMAPHORE_WORD_PLAIN)
    // (the word less one is below 2^31 exactly when no thread is counted in the high half and the count is not 0: one
    // subtraction and one test inside the exclusive pair, where a compare-exchange loop reads the word twice)
    uint64_t next;
    uint32_t failed;
    asm volatile(
        "1: ldaxr %x[next], [%[word]]\n"
        "   sub %x[next], %x[next], #1\n"
        "   tst %x[next], #0x0000ffff80000000\n"
        "   b.ne 2f\n"
        "   stlxr %w[failed], %x[next], [%[word]]\n"
        "   cbnz %w[failed], 1b\n"
        "   b 3f\n"
        "2: clrex\n"
        "   mov %w[failed], #1\n"
        "3:\n"
        : [next] "=&r"(next), [failed] "=&r"(failed)
        : [word] "r"(&word_)
        : "cc", "memory");
    return failed == 0;
#else
    uint64_t s = word_.load(std::memory_order_relaxed);
    while (((s - 1) & 0x0000FFFF80000000ull) == 0) {
      if (word_.compare_exchange_weak(s, s - 1, std::memory_order_seq_cst, std::memory_order_relaxed)) return true;
    }
    return false;
#endif
  }

  // Exactly nothing to take now (whoever waits): a poll's answer.
  [[gnu::always_inline]] inline bool Empty() const { return uint32_t(word_.load(std::memory_order_acquire)) == 0; }

  enum class Give { kDone, kLimit, kSlow };
  // n units (1 .. kMost), if nobody is in a slow section: kDone (the count before in *previous), kLimit (it would pass
  // the maximum: nothing changed), kSlow (take the mutex).
  [[gnu::always_inline]] inline Give TryGive(uint32_t n, int32_t* previous) {
    uint64_t s = word_.load(std::memory_order_relaxed);
    do {
      if ((s >> 32) != 0) return Give::kSlow;
      if (n > maximum_ - uint32_t(s)) return Give::kLimit;
    } while (!word_.compare_exchange_weak(s, s + n, std::memory_order_seq_cst, std::memory_order_relaxed));
    if (previous) *previous = int32_t(uint32_t(s));
    return Give::kDone;
  }

  bool GiveAny(uint32_t n, int32_t* previous, uint64_t* before) {
    uint64_t s = word_.load(std::memory_order_relaxed);
    do {
      if (n > maximum_ - uint32_t(s)) return false;
    } while (!word_.compare_exchange_weak(s, s + n, std::memory_order_seq_cst, std::memory_order_relaxed));
    if (previous) *previous = int32_t(uint32_t(s));
    *before = s;
    return true;
  }
  static uint32_t Slow(uint64_t s) { return uint32_t(s >> 32) & 0xFFFFu; }
  static uint32_t Sleepers(uint64_t s) { return uint32_t(s >> 48); }
  uint64_t Load() const { return word_.load(std::memory_order_seq_cst); }

  void Enter() { word_.fetch_add(kSlowOne, std::memory_order_seq_cst); }
  void Leave() { word_.fetch_sub(kSlowOne, std::memory_order_seq_cst); }
  void EnterSleep() { word_.fetch_add(kSleeperOne, std::memory_order_seq_cst); }
  void LeaveSleep() { word_.fetch_sub(kSleeperOne, std::memory_order_seq_cst); }

  // Under the condition's mutex, inside a slow section.
  uint32_t Count() const { return uint32_t(word_.load(std::memory_order_seq_cst)); }
  // The count after it. Never below 0 (a WaitAll that names one semaphore twice and finds one unit).
  uint32_t TakeLocked() {
    uint64_t s = word_.load(std::memory_order_relaxed);
    while (uint32_t(s) != 0) {
      if (word_.compare_exchange_weak(s, s - 1, std::memory_order_seq_cst, std::memory_order_relaxed)) return uint32_t(s) - 1;
    }
    return 0;
  }
  // Under the condition's mutex (TryGive said kSlow; the slow sections may have ended since, hence the loop).
  bool GiveLocked(uint32_t n, int32_t* previous) {
    uint64_t before;
    return GiveAny(n, previous, &before);
  }

 private:
  std::atomic<uint64_t> word_;
  const uint32_t maximum_;
};

template <typename Arbiter>
class SemaphoreSleepers {
 public:
  enum class Result { kTaken, kTimeout, kInterrupted };
  struct Outcome {
    Result result = Result::kTimeout;
    bool slept = false;
    bool locked_take = false;
    bool net = false;
  };

  template <typename LockedTake, typename Clock = std::chrono::steady_clock>
  Outcome Wait(SemaphoreWord& word, LockedTake&& locked_take, const std::atomic<bool>* interrupt, bool infinite,
               typename Clock::time_point deadline, int64_t net_ns) {
    Outcome out;
    bool unwoken = false;
    word.EnterSleep();
    for (;;) {
      const uint32_t seen = gen_.load(std::memory_order_seq_cst);
      const uint64_t s = word.Load();
      if (uint32_t(s) != 0) {
        if (SemaphoreWord::Slow(s) == 0) {
          if (word.TryTake()) {
            out.result = Result::kTaken;
            break;
          }
          continue;
        }
        if (locked_take()) {
          out.result = Result::kTaken;
          out.locked_take = true;
          break;
        }
      }
      if (interrupt && interrupt->load(std::memory_order_acquire)) {
        out.result = Result::kInterrupted;
        break;
      }
      int64_t ns = net_ns;
      if (!infinite) {
        const auto now = Clock::now();
        if (now >= deadline) break;
        const int64_t left = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now).count();
        if (left < ns) ns = left;
      }
      out.slept = true;
      const bool woken = Arbiter::WaitIfEqual(&gen_, seen, ns);
      unwoken = !woken && ns == net_ns && gen_.load(std::memory_order_seq_cst) == seen;
    }
    word.LeaveSleep();
    out.net = out.result != Result::kTimeout && unwoken;
    return out;
  }

  void Wake(uint32_t units, uint32_t sleepers) {
    gen_.fetch_add(1, std::memory_order_seq_cst);
    Arbiter::Wake(&gen_, int32_t(units < sleepers ? units : sleepers));
  }
  void WakeAll() {
    gen_.fetch_add(1, std::memory_order_seq_cst);
    Arbiter::Wake(&gen_, -1);
  }

 private:
  std::atomic<uint32_t> gen_{0};
};

}  // namespace rex::thread
