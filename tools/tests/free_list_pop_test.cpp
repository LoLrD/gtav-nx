#include "gtav/free_list_pop.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace {

constexpr uint32_t kThreads = 6, kNodes = 24, kNodeBytes = 32, kLimit = 256;
constexpr uint32_t kListAt = 64, kNodesAt = 128;

uint32_t Be32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}

void PutBe32(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

struct NodeList {
  alignas(64) uint8_t memory[4096]{};

  NodeList() {
    for (uint32_t i = 0; i < kNodes; ++i)
      PutBe32(memory + At(i), i + 1 < kNodes ? At(i + 1) : 0);
    PutBe32(memory + kListAt, At(0));
    PutBe32(memory + kListAt + 4, kNodes);
  }
  static uint32_t At(uint32_t i) { return kNodesAt + i * kNodeBytes; }
  uint64_t* Head() { return reinterpret_cast<uint64_t*>(memory + kListAt); }

  uint32_t Pop(bool exclusive) {
    if (exclusive) {
      const uint32_t node = gtav::free_list::PopNode(memory + kListAt, memory, 0x1000);
      return node ? (node - kNodesAt) / kNodeBytes : gtav::free_list::kNone;
    }
    for (;;) {
      uint64_t old = __atomic_load_n(Head(), __ATOMIC_ACQUIRE);
      const uint64_t value = __builtin_bswap64(old);
      const uint32_t node = uint32_t(value >> 32);
      if (!node) return gtav::free_list::kNone;
      const uint64_t next = uint64_t(Be32(memory + node)) << 32 | uint32_t(uint32_t(value) - 1);
      if (__atomic_compare_exchange_n(Head(), &old, __builtin_bswap64(next), false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
        return (node - kNodesAt) / kNodeBytes;
    }
  }
  void Push(uint32_t i) {
    uint64_t old = __atomic_load_n(Head(), __ATOMIC_RELAXED);
    for (;;) {
      const uint64_t value = __builtin_bswap64(old);
      PutBe32(memory + At(i), uint32_t(value >> 32));
      const uint64_t next = uint64_t(At(i)) << 32 | uint32_t(uint32_t(value) + 1);
      if (__atomic_compare_exchange_n(Head(), &old, __builtin_bswap64(next), false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
        return;
    }
  }
};

struct IndexList {
  alignas(64) uint8_t memory[8 + 2 * kLimit]{};

  IndexList() {
    for (uint32_t i = 0; i < kNodes; ++i) Link(i, i + 1 < kNodes ? i + 1 : 0xFFFF);
  }
  void Link(uint32_t i, uint32_t next) {
    memory[8 + 2 * i] = uint8_t(next >> 8);
    memory[9 + 2 * i] = uint8_t(next);
  }
  uint32_t* Head() { return reinterpret_cast<uint32_t*>(memory); }

  uint32_t Pop(bool exclusive) {
    if (exclusive) return gtav::free_list::PopIndex(memory, kLimit);
    for (;;) {
      uint32_t old = __atomic_load_n(Head(), __ATOMIC_ACQUIRE);
      const uint32_t i = __builtin_bswap32(old);
      if (i >= kLimit) return gtav::free_list::kNone;
      const uint32_t next = uint32_t(memory[8 + 2 * i]) << 8 | memory[9 + 2 * i];
      if (__atomic_compare_exchange_n(Head(), &old, __builtin_bswap32(next), false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
        return i;
    }
  }
  void Push(uint32_t i) {
    uint32_t old = __atomic_load_n(Head(), __ATOMIC_RELAXED);
    for (;;) {
      Link(i, __builtin_bswap32(old) & 0xFFFF);
      if (__atomic_compare_exchange_n(Head(), &old, __builtin_bswap32(i), false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED))
        return;
    }
  }
};

template <class List>
bool Run(const char* name, bool exclusive, uint32_t rounds) {
  List list;
  std::atomic<int> owner[kNodes]{};
  std::atomic<uint64_t> twice{0};
  std::vector<std::thread> threads;
  for (uint32_t t = 0; t < kThreads; ++t)
    threads.emplace_back([&, t] {
      uint32_t seed = t * 7919 + 1;
      for (uint32_t r = 0; r < rounds && !(twice.load(std::memory_order_relaxed) && !exclusive); ++r) {
        uint32_t held[3], n = 0;
        while (n < 3) {
          const uint32_t i = list.Pop(exclusive);
          if (i >= kNodes) break;
          if (owner[i].exchange(1)) twice.fetch_add(1);
          held[n++] = i;
        }
        seed = seed * 1103515245u + 12345u;
        if (n == 3 && (seed & 0x10000)) std::swap(held[0], held[2]);
        for (uint32_t k = 0; k < n; ++k) {
          owner[held[k]].store(0);
          list.Push(held[k]);
        }
      }
    });
  for (std::thread& t : threads) t.join();
  uint32_t left = 0;
  bool seen[kNodes]{};
  if (exclusive)
    for (uint32_t i; (i = list.Pop(true)) < kNodes && !seen[i]; ++left) seen[i] = true;
  const bool ok = exclusive ? twice == 0 && left == kNodes : twice != 0;
  std::printf("%s, %s: %llu handed out twice%s: %s\n", name, exclusive ? "exclusive pair" : "compare and swap",
              static_cast<unsigned long long>(twice.load()),
              exclusive ? (left == kNodes ? ", every node back" : ", nodes lost") : "", ok ? "as expected" : "FAILED");
  return ok;
}

}  // namespace

int main() {
  bool ok = Run<NodeList>("nodes", false, 20000000) && Run<IndexList>("indices", false, 20000000);
  ok &= Run<NodeList>("nodes", true, 1500000);
  ok &= Run<IndexList>("indices", true, 1500000);
  return ok ? 0 : 1;
}
