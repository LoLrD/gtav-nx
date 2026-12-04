#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace rex::audio {

struct XmaFrameNode {
  uint64_t key = 0;
  uint64_t format = 0;
  uint32_t prev_size = 0;
  uint32_t packet_size = 0;
  uint32_t pcm_bytes = 0;
  uint32_t cost = 0;
  uint8_t referenced = 0;
  uint32_t ring_next = 0, ring_prev = 0;
  std::unique_ptr<uint8_t[]> data;
  const uint8_t* prev() const { return data.get(); }
  const uint8_t* packet() const { return data.get() + prev_size; }
  const uint8_t* pcm() const { return data.get() + prev_size + packet_size; }
};

struct XmaFrameCache {
  std::mutex mutex;
  static constexpr uint32_t kNoNode = ~0u;
  std::deque<XmaFrameNode> nodes;
  uint32_t hand = kNoNode;
  uint32_t free_head = kNoNode;
  struct KeySlot {
    uint64_t key = 0;
    uint32_t index_plus1 = 0;
  };
  std::vector<KeySlot> table = std::vector<KeySlot>(size_t(1) << 16);
  size_t table_used = 0;
  size_t bytes = 0;
  size_t live = 0;
  uint64_t answered = 0, decoded = 0, caught_up = 0, unkeyed = 0, verified = 0, differ = 0, evicted = 0;
  uint64_t fresh = 0;
  uint64_t refused = 0;

  XmaFrameNode* Find(uint64_t key, uint64_t format, const uint8_t* prev, uint32_t prev_size, const uint8_t* data,
                     uint32_t size, uint32_t pcm_bytes);
  void Add(size_t limit, uint64_t key, uint64_t format, const uint8_t* prev, uint32_t prev_size, const uint8_t* data,
           uint32_t size, const uint8_t* pcm, uint32_t pcm_bytes);
  size_t Trim(size_t bytes) noexcept;
};

}  // namespace rex::audio
