#include <cstring>
#include <new>

#include <rex/audio/xma/frame_cache.h>

namespace rex::audio {

namespace {

size_t SlotOf(const XmaFrameCache& c, uint64_t key) { return size_t(key ^ (key >> 32)) & (c.table.size() - 1); }

void ReserveKey(XmaFrameCache& c) {
  if ((c.table_used + 1) * 2 <= c.table.size()) return;
  std::vector<XmaFrameCache::KeySlot> old(c.table.size() * 2);
  old.swap(c.table);
  for (const XmaFrameCache::KeySlot& s : old) {
    if (!s.index_plus1) continue;
    size_t i = SlotOf(c, s.key);
    while (c.table[i].index_plus1) i = (i + 1) & (c.table.size() - 1);
    c.table[i] = s;
  }
}

void InsertKey(XmaFrameCache& c, uint64_t key, uint32_t index) {
  size_t i = SlotOf(c, key);
  while (c.table[i].index_plus1) i = (i + 1) & (c.table.size() - 1);
  c.table[i].key = key;
  c.table[i].index_plus1 = index + 1;
  ++c.table_used;
}

void EraseKey(XmaFrameCache& c, uint64_t key, uint32_t index) {
  const size_t mask = c.table.size() - 1;
  size_t i = SlotOf(c, key);
  for (;; i = (i + 1) & mask) {
    if (!c.table[i].index_plus1) return;
    if (c.table[i].index_plus1 == index + 1) break;
  }
  for (size_t j = i;;) {
    j = (j + 1) & mask;
    if (!c.table[j].index_plus1) break;
    const size_t home = SlotOf(c, c.table[j].key);
    const bool stays = i <= j ? (i < home && home <= j) : (i < home || home <= j);
    if (stays) continue;
    c.table[i] = c.table[j];
    i = j;
  }
  c.table[i] = XmaFrameCache::KeySlot{};
  --c.table_used;
}

bool EvictOne(XmaFrameCache& c) {
  while (c.hand != XmaFrameCache::kNoNode) {
    const uint32_t index = c.hand;
    XmaFrameNode& n = c.nodes[index];
    c.hand = n.ring_next;
    if (n.referenced) {
      n.referenced = 0;
      continue;
    }
    if (n.ring_next == index) {
      c.hand = XmaFrameCache::kNoNode;
    } else {
      c.nodes[n.ring_prev].ring_next = n.ring_next;
      c.nodes[n.ring_next].ring_prev = n.ring_prev;
    }
    EraseKey(c, n.key, index);
    c.bytes -= n.cost;
    n.cost = 0;
    n.data.reset();
    n.ring_next = c.free_head;
    c.free_head = index;
    --c.live;
    ++c.evicted;
    return true;
  }
  return false;
}

bool ReserveNode(XmaFrameCache& c) {
  try {
    if (c.free_head == XmaFrameCache::kNoNode) {
      c.nodes.emplace_back().ring_next = XmaFrameCache::kNoNode;
      c.free_head = uint32_t(c.nodes.size() - 1);
    }
    ReserveKey(c);
  } catch (const std::bad_alloc&) {
    return false;
  }
  return true;
}

}  // namespace

XmaFrameNode* XmaFrameCache::Find(uint64_t key, uint64_t format, const uint8_t* prev, uint32_t prev_size,
                                  const uint8_t* data, uint32_t size, uint32_t pcm_bytes) {
  for (size_t i = SlotOf(*this, key); table[i].index_plus1; i = (i + 1) & (table.size() - 1)) {
    if (table[i].key != key) continue;
    XmaFrameNode& n = nodes[table[i].index_plus1 - 1];
    if (n.format != format || n.prev_size != prev_size || n.packet_size != size || n.pcm_bytes != pcm_bytes) continue;
    if (std::memcmp(n.packet(), data, size) == 0 && std::memcmp(n.prev(), prev, prev_size) == 0) return &n;
  }
  return nullptr;
}

void XmaFrameCache::Add(size_t limit, uint64_t key, uint64_t format, const uint8_t* prev, uint32_t prev_size,
                        const uint8_t* data, uint32_t size, const uint8_t* pcm, uint32_t pcm_bytes) {
  const size_t need = size_t(prev_size) + size + pcm_bytes;
  const size_t cost = sizeof(XmaFrameNode) + need;
  if (cost > limit) return;
  std::unique_ptr<uint8_t[]> storage(new (std::nothrow) uint8_t[need]);
  while (storage && bytes + cost > limit && EvictOne(*this)) {
  }
  if (!storage || !ReserveNode(*this)) {
    ++refused;
    return;
  }
  const uint32_t index = free_head;
  XmaFrameNode& n = nodes[index];
  free_head = n.ring_next;
  if (hand == kNoNode) {
    n.ring_next = n.ring_prev = hand = index;
  } else {
    XmaFrameNode& at = nodes[hand];
    n.ring_next = hand;
    n.ring_prev = at.ring_prev;
    nodes[at.ring_prev].ring_next = index;
    at.ring_prev = index;
  }
  n.key = key;
  n.format = format;
  n.prev_size = prev_size;
  n.packet_size = size;
  n.pcm_bytes = pcm_bytes;
  n.cost = uint32_t(cost);
  n.referenced = 0;
  n.data = std::move(storage);
  std::memcpy(n.data.get(), prev, prev_size);
  std::memcpy(n.data.get() + prev_size, data, size);
  std::memcpy(n.data.get() + prev_size + size, pcm, pcm_bytes);
  InsertKey(*this, key, index);
  bytes += cost;
  ++live;
}

size_t XmaFrameCache::Trim(size_t wanted) noexcept {
  const size_t before = bytes;
  while (before - bytes < wanted && EvictOne(*this)) {
  }
  return before - bytes;
}

}  // namespace rex::audio
