#include "cpu/banjo_hot_shadow.h"

#include <rex/platform.h>

#if REX_PLATFORM_MAC

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <mutex>

#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <sys/mman.h>

#include <rex/exception_handler.h>

namespace banjo::hot {
namespace {

constexpr uint64_t kPage = 16384;
constexpr uint64_t kSpan = 0x100000000ull + 0x10000;
constexpr uint32_t kPages = uint32_t(kSpan / kPage);
constexpr uint32_t kKept = 4096;
constexpr uint32_t kSlots = 64;

struct Slot {
  std::atomic<bool> used{false};
  std::atomic<uint8_t*> base{nullptr};
  const uint8_t* live = nullptr;
  uint8_t* kept = nullptr;
  uint32_t* pages = nullptr;
  uint32_t count = 0;
  bool whole = true;
};

std::array<Slot, kSlots> g_slots;

void* Reserve(uint64_t size, int access) {
  void* at = mmap(nullptr, size, access, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  return at == MAP_FAILED ? nullptr : at;
}

int SlotOf(const uint8_t* at) {
  for (uint32_t i = 0; i < kSlots; ++i) {
    const uint8_t* base = g_slots[i].base.load(std::memory_order_acquire);
    if (base && at >= base && at < base + kSpan) return int(i);
  }
  return -1;
}

bool Fill(Slot& s, uint32_t page) {
  const uint32_t* end = s.pages + s.count;
  if (std::find(s.pages, const_cast<uint32_t*>(end), page) != end) {
    ++page;
    if (page >= kPages || std::find(s.pages, const_cast<uint32_t*>(end), page) != end) return false;
  }
  uint8_t* to = s.base.load(std::memory_order_relaxed) + page * kPage;
  if (mprotect(to, kPage, PROT_READ | PROT_WRITE) != 0) return false;
  const bool keep = s.count < kKept;
  uint8_t* first = keep ? s.kept + s.count * kPage : to;
  mach_vm_size_t got = 0;
  if (mach_vm_read_overwrite(mach_task_self(), mach_vm_address_t(s.live + page * kPage), kPage,
                             mach_vm_address_t(first), &got) != KERN_SUCCESS)
    std::memset(first, 0, kPage);
  if (keep)
    std::memcpy(to, first, kPage);
  else
    s.whole = false;
  s.pages[s.count++] = page;
  return true;
}

bool OnFault(rex::arch::Exception* ex, void*) {
  if (ex->code() != rex::arch::Exception::Code::kAccessViolation) return false;
  const auto* at = reinterpret_cast<const uint8_t*>(uintptr_t(ex->fault_address()));
  const int i = SlotOf(at);
  if (i < 0) return false;
  Slot& s = g_slots[i];
  return Fill(s, uint32_t(uint64_t(at - s.base.load(std::memory_order_relaxed)) / kPage));
}

bool Map(Slot& s) {
  static std::once_flag installed;
  std::call_once(installed, [] { rex::arch::ExceptionHandler::Install(OnFault, nullptr); });
  s.kept = static_cast<uint8_t*>(Reserve(kKept * kPage, PROT_READ | PROT_WRITE));
  s.pages = static_cast<uint32_t*>(Reserve(uint64_t(kPages) * sizeof(uint32_t), PROT_READ | PROT_WRITE));
  auto* base = static_cast<uint8_t*>(Reserve(kSpan, PROT_NONE));
  if (!s.kept || !s.pages || !base) return false;
  s.base.store(base, std::memory_order_release);
  return true;
}

}  // namespace

bool Shadow::Supported() { return true; }

bool Shadow::Holds(const uint8_t* base) { return SlotOf(base) >= 0; }

Shadow::Shadow(uint8_t* live) {
  for (uint32_t i = 0; i < kSlots; ++i) {
    Slot& s = g_slots[i];
    if (s.used.load(std::memory_order_relaxed) || s.used.exchange(true, std::memory_order_acquire)) continue;
    if (!s.base.load(std::memory_order_relaxed) && !Map(s)) return;
    s.live = live;
    s.count = 0;
    s.whole = true;
    slot_ = int(i);
    return;
  }
}

Shadow::~Shadow() {
  if (slot_ < 0) return;
  Slot& s = g_slots[slot_];
  uint8_t* base = s.base.load(std::memory_order_relaxed);
  std::sort(s.pages, s.pages + s.count);
  for (uint32_t i = 0; i < s.count;) {
    uint32_t n = 1;
    while (i + n < s.count && s.pages[i + n] == s.pages[i] + n) ++n;
    mmap(base + s.pages[i] * kPage, n * kPage, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0);
    i += n;
  }
  constexpr uint32_t kCheap = 64;
  if (s.count > kCheap) madvise(s.kept + kCheap * kPage, (std::min(s.count, kKept) - kCheap) * kPage, MADV_FREE);
  s.used.store(false, std::memory_order_release);
}

uint8_t* Shadow::base() const { return slot_ < 0 ? nullptr : g_slots[slot_].base.load(std::memory_order_relaxed); }

bool Shadow::whole() const { return slot_ >= 0 && g_slots[slot_].whole; }

void Shadow::Reset() {
  Slot& s = g_slots[slot_];
  uint8_t* base = s.base.load(std::memory_order_relaxed);
  for (uint32_t i = 0; i < std::min(s.count, kKept); ++i) std::memcpy(base + s.pages[i] * kPage, s.kept + i * kPage, kPage);
}

}  // namespace banjo::hot

#else

namespace banjo::hot {

bool Shadow::Supported() { return false; }
bool Shadow::Holds(const uint8_t*) { return false; }
Shadow::Shadow(uint8_t*) {}
Shadow::~Shadow() {}
uint8_t* Shadow::base() const { return nullptr; }
bool Shadow::whole() const { return false; }
void Shadow::Reset() {}

}  // namespace banjo::hot

#endif
