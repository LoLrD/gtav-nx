#include "gtav_worker_pool.h"
#include "gtav_guest.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/system/xthread.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_diag_pool_jobs, false, "GTAV",
                    "Diagnostics: how long the main thread waits for the job pool and the task manager, what its waits for "
                    "a scene scan are made of and how long the job pool's jobs run, logged every 10 s as [pool-waits] and "
                    "[pool-jobs]")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_BOOL(gtav_diag_pose_waits, false, "GTAV",
                    "Diagnostics: how long the main thread waits for the poses it gives out after the camera, when each is "
                    "ready and when the game first asks for that skeleton, and what waiting for each pose there would save, "
                    "logged every 10 s as [pose-waits]")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(gtav_diag_pose_delay_us, 0, "GTAV",
                     "Diagnostics, with gtav_diag_pose_waits: the main thread is kept busy this many microseconds after that "
                     "wait, to see how much of a millisecond there reaches the frame")
    .range(0, 5000);

REX_EXTERN(__imp__sub_8321CF20);
REX_EXTERN(__imp__sub_83216200);
REX_EXTERN(__imp__sub_8321CEE0);
REX_EXTERN(__imp__sub_8321E5A8);

namespace {
using namespace gtav::guest;
using gtav::PoolWait;

constexpr uint32_t Data(uint32_t high, uint32_t low) { return (high << 16) + low; }

constexpr uint32_t kPool = Data(0x83D2, 0x7D60);
constexpr uint32_t kScanStart = Data(0x835A, 0x20E0);
constexpr uint32_t kScanPart = Data(0x8359, 0xC820);
constexpr uint32_t kWorkers = 4;
constexpr uint32_t kRing = 256;
constexpr uint32_t kFunctions = 64;

int64_t Now() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool On() {
  static const bool on = REXCVAR_GET(gtav_diag_pool_jobs);
  return on;
}

bool OnMain() {
  thread_local const bool main = [] {
    const rex::system::XThread* thread = rex::system::XThread::GetCurrentThread();
    return thread && thread->main_thread();
  }();
  return main;
}

struct Job {
  uint32_t function = 0, counter = 0;
  int64_t taken = 0, done = 0;
};

struct Worker {
  std::array<Job, kRing> jobs;
  std::atomic<uint64_t> count{0};
  std::atomic<uint32_t> counter{0};
  std::atomic<int64_t> taken{0};
};

struct FunctionStat {
  std::atomic<uint32_t> function{0};
  std::atomic<uint64_t> jobs{0}, run_ns{0}, longest_ns{0};
};

struct WaitStat {
  std::atomic<uint64_t> waits{0}, total_ns{0};
};

struct ScanStat {
  std::atomic<uint64_t> unstarted_ns{0}, running_ns{0}, woken_ns{0}, unseen_ns{0};
};

std::array<Worker, kWorkers> g_workers;
std::atomic<uint32_t> g_worker_count{0};
std::array<FunctionStat, kFunctions> g_functions;
std::array<WaitStat, size_t(PoolWait::kKinds)> g_waits;
ScanStat g_scan;
std::atomic<int64_t> g_logged_at{0};

thread_local Worker* t_worker = nullptr;
thread_local Job t_job;

void AddMax(std::atomic<uint64_t>& most, uint64_t v) {
  uint64_t seen = most.load(std::memory_order_relaxed);
  while (v > seen && !most.compare_exchange_weak(seen, v, std::memory_order_relaxed)) {
  }
}

FunctionStat* StatOf(uint32_t function) {
  for (uint32_t k = 0; k < kFunctions; ++k) {
    FunctionStat& s = g_functions[((function >> 3) + k) % kFunctions];
    uint32_t seen = s.function.load(std::memory_order_relaxed);
    if (seen == 0 && s.function.compare_exchange_strong(seen, function, std::memory_order_relaxed)) return &s;
    if (seen == function) return &s;
  }
  return nullptr;
}

uint32_t CounterOf(uint8_t* base, uint32_t entry, uint32_t function) {
  if (function == kScanStart) return Get(Host(base, entry + 24));
  if (function == kScanPart) return Get(Host(base, entry + 16));
  return 0;
}

void TakeJob(uint8_t* base, uint32_t entry) {
  if (!entry) return;
  const uint32_t function = Get(Host(base, entry + 48));
  t_job = {function, CounterOf(base, entry, function), Now(), 0};
  if (!t_worker || !t_job.counter) return;
  t_worker->taken.store(t_job.taken, std::memory_order_relaxed);
  t_worker->counter.store(t_job.counter, std::memory_order_release);
}

void FinishJob() {
  if (!t_job.function) return;
  t_job.done = Now();
  const uint64_t run = uint64_t(t_job.done - t_job.taken);
  if (FunctionStat* s = StatOf(t_job.function)) {
    s->jobs.fetch_add(1, std::memory_order_relaxed);
    s->run_ns.fetch_add(run, std::memory_order_relaxed);
    AddMax(s->longest_ns, run);
  }
  if (t_worker && t_job.counter) {
    const uint64_t n = t_worker->count.load(std::memory_order_relaxed);
    t_worker->jobs[n % kRing] = t_job;
    t_worker->count.store(n + 1, std::memory_order_release);
    t_worker->counter.store(0, std::memory_order_release);
  }
  t_job.function = 0;
}

void LogPool() {
  const int64_t now = Now() / 1000000000;
  int64_t last = g_logged_at.load(std::memory_order_relaxed);
  if (now - last < 10 || !g_logged_at.compare_exchange_strong(last, now) || !last) return;
  const auto take = [](std::atomic<uint64_t>& v) { return v.exchange(0, std::memory_order_relaxed); };
  const auto ms = [&](std::atomic<uint64_t>& v) { return double(take(v)) / 1e6; };
  static constexpr const char* kNames[] = {"scene jobs", "job packets", "the task manager's single tasks",
                                           "the task manager's task groups"};
  for (size_t k = 0; k < g_waits.size(); ++k) {
    const uint64_t waits = take(g_waits[k].waits);
    const double total = ms(g_waits[k].total_ns);
    std::string parts;
    if (PoolWait(k) == PoolWait::kScene) {
      const double unstarted = ms(g_scan.unstarted_ns), running = ms(g_scan.running_ns), woken = ms(g_scan.woken_ns);
      parts = fmt::format("; by the last job of the scan waited for: not started {:.1f}, running {:.1f}, finished and the "
                          "main thread not running {:.1f}, no such job seen {:.1f} ms",
                          unstarted, running, woken, ms(g_scan.unseen_ns));
    }
    REXLOG_INFO("[pool-waits] 10 s, the main thread's waits for {}: {} waits {:.1f} ms{}", kNames[k], waits, total, parts);
  }
  std::vector<std::pair<double, std::string>> lines;
  for (FunctionStat& s : g_functions) {
    const uint32_t function = s.function.load(std::memory_order_relaxed);
    const uint64_t jobs = take(s.jobs);
    const double run = ms(s.run_ns), longest = ms(s.longest_ns);
    if (function && jobs)
      lines.emplace_back(run, fmt::format(" {:08X} {} jobs {:.1f} ms, longest {:.2f};", function, jobs, run, longest));
  }
  std::sort(lines.rbegin(), lines.rend());
  std::string all;
  for (const auto& [run, line] : lines) all += line;
  REXLOG_INFO("[pool-jobs] 10 s, by the function a worker took from the queue:{}", all);
}

void SplitScanWait(uint32_t counter, int64_t from, int64_t to) {
  Job last;
  const uint32_t workers = std::min(g_worker_count.load(std::memory_order_acquire), kWorkers);
  for (uint32_t i = 0; i < workers; ++i) {
    const Worker& w = g_workers[i];
    if (w.counter.load(std::memory_order_acquire) == counter) last = {0, counter, w.taken.load(std::memory_order_relaxed), to};
    const uint64_t n = w.count.load(std::memory_order_acquire);
    for (uint64_t k = n; k-- > 0 && n - k < kRing / 2;) {
      const Job& job = w.jobs[k % kRing];
      if (job.done < from) break;
      if (job.counter == counter && job.done > last.done) last = job;
    }
  }
  if (!last.counter) {
    g_scan.unseen_ns.fetch_add(uint64_t(to - from), std::memory_order_relaxed);
    return;
  }
  const int64_t taken = std::clamp(last.taken, from, to), done = std::clamp(last.done, taken, to);
  g_scan.unstarted_ns.fetch_add(uint64_t(taken - from), std::memory_order_relaxed);
  g_scan.running_ns.fetch_add(uint64_t(done - taken), std::memory_order_relaxed);
  g_scan.woken_ns.fetch_add(uint64_t(to - done), std::memory_order_relaxed);
}

constexpr uint32_t kGiveOut = Data(0x8283, 0x5118);
constexpr uint32_t kPoseStart = Data(0x8344, 0xAFF8);
constexpr uint32_t kPoseEnd = Data(0x8344, 0x45B0);
constexpr uint32_t kPhaseFunctions = Data(0x83E1, 0x1568);
constexpr uint32_t kPhases[] = {5, 8};
constexpr uint32_t kTreeOfPhase = Data(0x839C, 0xD4C8);
constexpr uint32_t kWaitsForPerson = Data(0x83E3, 0x7BB8) + 4;
constexpr uint32_t kPoolLevels = 4, kPoolLevelSize = 8200, kPoolLevelJobs = 1024;
constexpr uint32_t kSystems[] = {
    Data(0x8273, 0x6088), Data(0x825F, 0xBA40), Data(0x826B, 0xAA70), Data(0x8280, 0xF558), Data(0x822D, 0xFD50),
    Data(0x822E, 0x3880), Data(0x824C, 0x9948), Data(0x8283, 0x4008), Data(0x8229, 0xDE50), Data(0x8228, 0x94E8),
    Data(0x8227, 0xC9C8), Data(0x826D, 0x4460), Data(0x822C, 0x9388), Data(0x82E0, 0x7448), Data(0x82F5, 0xE3E0),
    Data(0x8273, 0xB0B8), Data(0x8248, 0xEA58)};
constexpr size_t kSystemCount = std::size(kSystems);
constexpr size_t kBetween = kSystemCount, kAfterList = kSystemCount + 1, kPlaces = kSystemCount + 2;
constexpr uint32_t kSkeletonSlot = 32;
constexpr uint32_t kNoTree = 12;
constexpr size_t kPoseRing = 1024, kStarts = 512, kSeen = 512, kReaders = 8;
constexpr double kSlowMs = 40.0;

struct Pose {
  std::atomic<uint32_t> tree{0};
  std::atomic<int64_t> start{0}, end{0};
};

struct Start {
  std::atomic<uint32_t> tree{0};
  std::atomic<int64_t> at{0};
};

struct Read {
  uint32_t tree;
  int64_t at;
  size_t place;
};

struct Sum {
  uint64_t frames = 0, poses = 0, unread = 0, worth = 0;
  double wait = 0, stood = 0, started = 0, ran = 0, saved = 0, saved_at_end = 0;
  std::array<uint64_t, kPlaces> reads{};
  std::array<double, kPlaces> still{};
  uint64_t person_waits = 0;
  double person_wait = 0, person_unstarted = 0, person_saved = 0, pose_run = 0;
};

struct PersonWait {
  double ms;
  uint32_t unstarted;
};

bool g_pose_waits_on = false;
std::array<Pose, kPoseRing> g_ring;
std::atomic<uint64_t> g_ended{0};
std::array<Start, kStarts> g_starts;
std::array<PPCFunc*, kSystemCount> g_system_functions{};
std::array<PPCFunc*, std::size(kPhases)> g_phase_functions{};
std::array<PPCFunc*, kReaders> g_reader_functions{};
std::array<uint32_t, kReaders> g_reader_targets{}, g_reader_thunks{};
size_t g_readers = 0;
PPCFunc *g_give_out = nullptr, *g_pose_start = nullptr, *g_pose_end = nullptr;

std::vector<uint32_t> g_classes;
std::vector<Read> g_reads;
std::array<std::pair<uint32_t, uint64_t>, kSeen> g_seen{};
uint64_t g_frame = 0, g_ring_from = 0;
int64_t g_entered = 0, g_left = 0, g_list_end = 0, g_poses_logged_at = 0;
std::vector<int64_t> g_wait_starts;
std::vector<PersonWait> g_person_waits;
bool g_inside = false, g_collecting = false;
size_t g_place = kBetween;
std::array<Sum, 2> g_sums;

double Ms(int64_t ns) { return double(ns) / 1e6; }

void NoteTree(uint32_t tree, int64_t now) {
  auto& [seen, frame] = g_seen[(tree >> 4) % kSeen];
  if (seen == tree && frame == g_frame) return;
  seen = tree;
  frame = g_frame;
  g_reads.push_back({tree, now, g_place});
}

void NoteRead(uint8_t* base, uint32_t entity) {
  const uint32_t drawable = Get(Host(base, entity + 44));
  const uint32_t director = drawable ? Get(Host(base, drawable + 48)) : 0;
  if (!director) return;
  const uint32_t row = director + 4 * Get(Host(base, kTreeOfPhase)) + 141;
  const int64_t now = Now();
  for (uint32_t k = 0; k < 3; ++k) {
    const uint32_t place = *Host(base, row + k);
    if (place == kNoTree) continue;
    if (const uint32_t tree = Get(Host(base, director + 4 * (place + 10)))) NoteTree(tree + 16, now);
  }
}

template <size_t I>
void Reader(PPCContext& ctx, uint8_t* base) {
  if (OnMain() && g_collecting) NoteRead(base, ctx.r3.u32);
  rex::ppc::CallGuest(g_reader_functions[I], ctx, base);
}

template <size_t I>
void System(PPCContext& ctx, uint8_t* base) {
  g_place = I;
  rex::ppc::CallGuest(g_system_functions[I], ctx, base);
  g_place = I + 1 == kSystemCount ? kAfterList : kBetween;
  if (I + 1 == kSystemCount) g_list_end = Now();
}

template <size_t... I>
constexpr std::array<PPCFunc*, sizeof...(I)> Readers(std::index_sequence<I...>) {
  return {&Reader<I>...};
}

template <size_t... I>
constexpr std::array<PPCFunc*, sizeof...(I)> Systems(std::index_sequence<I...>) {
  return {&System<I>...};
}

void WatchClass(uint8_t* base, uint32_t table) {
  if (std::find(g_classes.begin(), g_classes.end(), table) != g_classes.end()) return;
  g_classes.push_back(table);
  static constexpr auto kReaderWrappers = Readers(std::make_index_sequence<kReaders>());
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  const uint32_t slot = table + kSkeletonSlot, target = Get(Host(base, slot));
  size_t i = 0;
  while (i < g_readers && g_reader_targets[i] != target) ++i;
  if (i == kReaders) {
    REXLOG_WARN("[pose-waits] class {:08X}: no room for its skeleton function {:08X}, its reads are not seen", table, target);
    return;
  }
  if (i == g_readers) {
    g_reader_targets[i] = target;
    g_reader_functions[i] = dispatcher->GetFunction(target);
    g_reader_thunks[i] = dispatcher->AllocateThunk(kReaderWrappers[i], 0);
    ++g_readers;
  }
  rex::system::kernel_memory()->LookupHeap(slot)->Protect(slot & ~0xFFFu, 0x1000,
                                                          rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite);
  Put(Host(base, slot), g_reader_thunks[i]);
  REXLOG_INFO("[pose-waits] class {:08X}: skeleton function {:08X} watched", table, target);
}

template <size_t I>
void Phase(PPCContext& ctx, uint8_t* base) {
  if (OnMain() && g_inside) WatchClass(base, Get(Host(base, ctx.r3.u32)));
  rex::ppc::CallGuest(g_phase_functions[I], ctx, base);
}

void PoseStart(PPCContext& ctx, uint8_t* base) {
  const uint32_t tree = Get(Host(base, ctx.r3.u32 + 4));
  Start& s = g_starts[(tree >> 4) % kStarts];
  s.at.store(Now(), std::memory_order_relaxed);
  s.tree.store(tree, std::memory_order_release);
  rex::ppc::CallGuest(g_pose_start, ctx, base);
}

void PoseEnd(PPCContext& ctx, uint8_t* base) {
  const uint32_t tree = Get(Host(base, ctx.r3.u32 + 4));
  const Start& s = g_starts[(tree >> 4) % kStarts];
  const int64_t start = s.tree.load(std::memory_order_acquire) == tree ? s.at.load(std::memory_order_relaxed) : 0;
  rex::ppc::CallGuest(g_pose_end, ctx, base);
  Pose& p = g_ring[g_ended.fetch_add(1, std::memory_order_acq_rel) % kPoseRing];
  p.start.store(start, std::memory_order_relaxed);
  p.end.store(Now(), std::memory_order_relaxed);
  p.tree.store(tree, std::memory_order_release);
}

uint32_t UnstartedPoses(uint8_t* base) {
  uint32_t poses = 0;
  for (uint32_t level = 0; level < kPoolLevels; ++level) {
    const uint32_t ring = kPool + level * kPoolLevelSize;
    const uint32_t to = Get(Host(base, ring));
    for (uint32_t n = Get(Host(base, ring + 4)); n != to && to - n <= kPoolLevelJobs; ++n) {
      const uint32_t job = Get(Host(base, ring + 4 * (n % kPoolLevelJobs + 2 + kPoolLevelJobs)));
      poses += job && Get(Host(base, job + 48)) == kPoseStart;
    }
  }
  return poses;
}

class PersonWaitTimer {
 public:
  explicit PersonWaitTimer(uint8_t* base) {
    if (!g_pose_waits_on || !OnMain() || Get(Host(base, kWaitsForPerson)) != 1) return;
    unstarted_ = UnstartedPoses(base);
    from_ = Now();
  }
  ~PersonWaitTimer() {
    if (from_) g_person_waits.push_back({Ms(Now() - from_), unstarted_});
  }
  PersonWaitTimer(const PersonWaitTimer&) = delete;
  PersonWaitTimer& operator=(const PersonWaitTimer&) = delete;

 private:
  uint32_t unstarted_ = 0;
  int64_t from_ = 0;
};

struct Given {
  uint32_t tree;
  int64_t start, end;
};

void CountFrame(int64_t next) {
  std::vector<Given> given;
  int64_t ran = 0;
  uint64_t ended = 0;
  const uint64_t to = g_ended.load(std::memory_order_acquire);
  for (uint64_t n = std::max(g_ring_from, to > kPoseRing ? to - kPoseRing : 0); n < to; ++n) {
    const Pose& p = g_ring[n % kPoseRing];
    const Given one{p.tree.load(std::memory_order_acquire), p.start.load(std::memory_order_relaxed),
                    p.end.load(std::memory_order_relaxed)};
    if (one.start) ran += one.end - one.start, ++ended;
    if (one.start && one.start < g_left && one.end > g_entered) given.push_back(one);
  }
  Given last{};
  for (const Given& one : given)
    if (one.end > last.end) last = one;
  int64_t from = g_left;
  for (const int64_t wait : g_wait_starts)
    if (wait <= last.end) from = wait;
  const int64_t ready = std::clamp(last.end, from, g_left);
  const double wait = Ms(ready - from);
  std::array<uint64_t, kPlaces> reads{};
  std::array<double, kPlaces> still{};
  int64_t saved = ready - from;
  for (const Read& r : g_reads) {
    const auto it = std::find_if(given.begin(), given.end(), [&](const Given& one) { return one.tree == r.tree; });
    if (it == given.end()) continue;
    ++reads[r.place];
    const int64_t late = std::min(it->end, ready) - (r.at - saved);
    if (late <= 0) continue;
    saved -= late;
    still[r.place] += Ms(late);
  }
  const auto unread = std::count_if(given.begin(), given.end(), [](const Given& one) {
    return std::none_of(g_reads.begin(), g_reads.end(), [&](const Read& r) { return r.tree == one.tree; });
  });
  const double stood = g_wait_starts.empty() ? 0.0 : Ms(g_left - g_wait_starts.back());
  const double pose_run = ended ? Ms(ran) / double(ended) : 0.0;
  double person_wait = 0, person_unstarted = 0, person_saved = 0;
  for (const PersonWait& w : g_person_waits) {
    person_wait += w.ms;
    if (!w.unstarted) continue;
    person_unstarted += w.ms;
    person_saved += w.ms - pose_run;
  }
  const int64_t end = g_list_end > g_left ? g_list_end : next;
  const int64_t at_end = ready - from - std::max<int64_t>(0, ready - (end - (ready - from)));
  for (size_t k = 0; k < g_sums.size(); ++k) {
    if (k == 1 && Ms(next - g_entered) <= kSlowMs) continue;
    Sum& s = g_sums[k];
    ++s.frames;
    s.poses += given.size();
    s.unread += unread;
    s.worth += Ms(saved) >= 1.0;
    s.wait += wait;
    s.stood += stood;
    s.started += last.end > from ? Ms(std::max<int64_t>(0, last.start - from)) : 0.0;
    s.ran += Ms(last.end - last.start);
    s.saved += Ms(saved);
    s.saved_at_end += Ms(at_end);
    s.person_waits += g_person_waits.size();
    s.person_wait += person_wait;
    s.person_unstarted += person_unstarted;
    s.person_saved += person_saved;
    s.pose_run += pose_run;
    for (size_t i = 0; i < kPlaces; ++i) {
      s.reads[i] += reads[i];
      s.still[i] += still[i];
    }
  }
}

void LogSums() {
  static constexpr const char* kNames[] = {"all", "over 40 ms"};
  for (size_t k = 0; k < g_sums.size(); ++k) {
    const Sum& s = g_sums[k];
    if (!s.frames) continue;
    const double n = double(s.frames);
    std::string places;
    for (size_t i = 0; i < kPlaces; ++i) {
      if (!s.reads[i]) continue;
      const std::string name = i == kBetween ? "between" : i == kAfterList ? "after the list" : fmt::format("{:08X}", kSystems[i]);
      places += fmt::format(" {} {:.1f} reads {:.2f} ms;", name, double(s.reads[i]) / n, s.still[i] / n);
    }
    REXLOG_INFO("[pose-waits] {} frames, {}: waited {:.2f} ms a frame for {:.1f} poses (stood {:.2f}), the last one started {:.2f} after the "
                "wait began and ran {:.2f}; waiting for each at its first read saves {:.2f}, for all after the update list "
                "{:.2f}; 1 ms or more in {:.0f} %; not read {:.1f}; still waited, by the first reader:{}",
                s.frames, kNames[k], s.wait / n, double(s.poses) / n, s.stood / n, s.started / n, s.ran / n, s.saved / n,
                s.saved_at_end / n, 100.0 * double(s.worth) / n, double(s.unread) / n, places);
    REXLOG_INFO("[pose-waits] {} frames, {}: waited {:.2f} ms a frame in {:.1f} waits for the next person, {:.2f} of it with a pose "
                "not started; a pose runs {:.2f}, the main thread doing one itself there saves {:.2f}",
                s.frames, kNames[k], s.person_wait / n, double(s.person_waits) / n, s.person_unstarted / n, s.pose_run / n,
                s.person_saved / n);
  }
  g_sums = {};
}

void Busy(int32_t us) {
  const int64_t until = Now() + int64_t(us) * 1000;
  while (Now() < until) {
  }
}

void WatchPhases(uint8_t* base);

void GiveOut(PPCContext& ctx, uint8_t* base) {
  const int64_t now = Now();
  if (g_entered) CountFrame(now);
  if (!g_poses_logged_at) {
    WatchPhases(base);
    g_poses_logged_at = now;
  }
  if (now - g_poses_logged_at >= 10'000'000'000) {
    LogSums();
    g_poses_logged_at = now;
  }
  g_reads.clear();
  ++g_frame;
  g_ring_from = g_ended.load(std::memory_order_acquire);
  g_entered = now;
  g_list_end = 0;
  g_wait_starts.clear();
  g_person_waits.clear();
  g_collecting = false;
  g_inside = true;
  rex::ppc::CallGuest(g_give_out, ctx, base);
  g_inside = false;
  g_left = Now();
  g_place = kBetween;
  g_collecting = true;
  if (const int32_t us = REXCVAR_GET(gtav_diag_pose_delay_us)) Busy(us);
}

PPCFunc* Replace(uint32_t address, PPCFunc* with) {
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  PPCFunc* const was = dispatcher->GetFunction(address);
  dispatcher->SetFunction(address, with);
  return was;
}

void WatchPhases(uint8_t* base) {
  static constexpr std::array<PPCFunc*, std::size(kPhases)> kPhaseWrappers{&Phase<0>, &Phase<1>};
  for (size_t i = 0; i < kPhaseWrappers.size(); ++i)
    g_phase_functions[i] = Replace(Get(Host(base, kPhaseFunctions + 4 * kPhases[i])), kPhaseWrappers[i]);
}

}  // namespace

namespace gtav {

MainPoolWait::MainPoolWait(PoolWait kind, uint32_t counter) : kind_(kind), counter_(counter) {
  if (On() && OnMain()) from_ = Now();
}

MainPoolWait::~MainPoolWait() {
  if (!from_) return;
  const int64_t to = Now();
  WaitStat& w = g_waits[size_t(kind_)];
  w.waits.fetch_add(1, std::memory_order_relaxed);
  w.total_ns.fetch_add(uint64_t(to - from_), std::memory_order_relaxed);
  if (counter_) SplitScanWait(counter_, from_, to);
  LogPool();
}

void InstallPoseWaits() {
  if (!REXCVAR_GET(gtav_diag_pose_waits)) return;
  static constexpr auto kSystemWrappers = Systems(std::make_index_sequence<kSystemCount>());
  g_reads.reserve(1024);
  g_wait_starts.reserve(64);
  g_person_waits.reserve(64);
  g_pose_start = Replace(kPoseStart, &PoseStart);
  g_pose_end = Replace(kPoseEnd, &PoseEnd);
  for (size_t i = 0; i < kSystemCount; ++i) g_system_functions[i] = Replace(kSystems[i], kSystemWrappers[i]);
  g_give_out = Replace(kGiveOut, &GiveOut);
  g_pose_waits_on = true;
  REXLOG_INFO("[pose-waits] on");
}

void MainThreadWaits() {
  if (g_pose_waits_on && OnMain() && g_inside) g_wait_starts.push_back(Now());
}

}  // namespace gtav

REX_HOOK_RAW(sub_8321CF20) {
  if (!On() || ctx.r3.u32 != kPool) return __imp__sub_8321CF20(ctx, base);
  if (!t_worker) {
    const uint32_t i = g_worker_count.fetch_add(1, std::memory_order_acq_rel);
    if (i < kWorkers) t_worker = &g_workers[i];
  }
  FinishJob();
  __imp__sub_8321CF20(ctx, base);
  TakeJob(base, ctx.r3.u32);
}

REX_HOOK_RAW(sub_83216200) {
  const gtav::MainPoolWait wait(PoolWait::kPacket);
  const PersonWaitTimer person(base);
  __imp__sub_83216200(ctx, base);
}

REX_HOOK_RAW(sub_8321CEE0) {
  const gtav::MainPoolWait wait(PoolWait::kTask);
  __imp__sub_8321CEE0(ctx, base);
}

REX_HOOK_RAW(sub_8321E5A8) {
  const gtav::MainPoolWait wait(PoolWait::kTasks);
  __imp__sub_8321E5A8(ctx, base);
}
