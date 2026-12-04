// gtav - one guest frame as recorded for the native renderer.
//
// Guest threads append commands between two Swaps; the render thread replays them. Bulky
// per-command state (register shadow, constants, index data) lives in the packet's byte arena
// and is referenced by offset, so a frame is two allocations however many draws it has.

#pragma once

#include <atomic>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace gtav::native {

// Copied verbatim from the D3D device at draw time (offsets in d3d_map.h).
constexpr uint32_t kRegShadowBegin = 10112;  // bool/loop constants, then register blocks
constexpr uint32_t kRegShadowEnd = 11008;
constexpr uint32_t kRegShadowSize = kRegShadowEnd - kRegShadowBegin;
constexpr uint32_t kFetchSize = 32 * 6 * 4;
constexpr uint32_t kAluSize = 256 * 16;
constexpr uint32_t kMaxVertexElements = 16;
constexpr uint32_t kMaxStreams = 4;
constexpr uint32_t kWritebackMaxTexels = 128 * 128;
constexpr uint32_t kWritebackPage = 4096;

struct VertexElement {  // D3DVERTEXELEMENT9 as the XDK stores it (host-endian copy)
  uint16_t stream, offset;
  uint32_t type;
  uint8_t method, usage, usage_index, pad;
};

struct StreamBinding {
  uint32_t address = 0;  // guest physical
  uint32_t size = 0;     // bytes, from the vertex buffer's fetch constant
  uint32_t offset = 0, stride = 0;
  uint32_t endian = 0;   // fetch constant endian mode (xenos::Endian)
};

enum class CommandKind : uint8_t { kDraw, kClear, kResolve, kQuery };

constexpr uint8_t kNoDrawList = 0xFF;

struct ConstantUse;  // shaders.h

struct DrawCommand {
  bool indexed = false;
  bool index32 = false;
  uint32_t primitive = 0;
  int32_t base_vertex = 0;
  uint32_t start = 0, count = 0;
  uint32_t index_address = 0, index_size = 0;  // guest physical, bytes
  // BeginVertices/EndVertices draws: stream 0 is CPU-written data copied into the arena.
  uint32_t inline_vertices = 0, inline_size = 0;
  // BeginIndexedVertices draws: the CPU-written indices, copied into the arena as well.
  uint32_t inline_indices = 0, inline_index_size = 0;
  bool is_inline = false;
  uint64_t vs_hash = 0, ps_hash = 0;
  uint64_t ps_ucode_hash = 0;  // Xenia's key, for comparisons with the emulator
  uint32_t regs = 0, fetch = 0, vs_consts = 0, ps_consts = 0;  // arena offsets
  // Float constant registers the shaders read: only these are copied (blocks are kAluSize, the rest
  // undefined).
  uint16_t vs_const_count = 256, ps_const_count = 256;
  const ConstantUse* vs_use = nullptr;  // the registers each shader reads (shaders.h); null = all
  const ConstantUse* ps_use = nullptr;
  uint32_t element_count = 0;
  VertexElement elements[kMaxVertexElements];
  StreamBinding streams[kMaxStreams];
  uint32_t render_targets[4] = {}, depth_stencil = 0;  // guest surface objects
  uint64_t data_hash = 0;  // sampled hash of the vertex/index data at capture (DrawDataHash)
  // --gtav_native_snapshot_draws: the vertices the draw reaches and its index slice, copied into the
  // arena at the D3D call (snap_index holds indices [start, start + count)).
  uint32_t snap_first = 0, snap_vertices = 0;  // vertices [snap_first, snap_first + snap_vertices)
  uint32_t snap_stream[kMaxStreams] = {};
  uint32_t snap_index = 0, snap_index_size = 0;
  uint32_t fence = 0;  // the device's next GPU fence value when the draw was issued (or its command buffer ran)
  bool light_fill = false;
};

// Hash of the exact guest bytes a draw reads (its index slice and the vertex range those indices
// reach, sampled to 32 places per range), to see whether the game rewrote that memory between the
// D3D call and the renderer reading it.
template <typename Translate>
uint64_t DrawDataHash(const DrawCommand& d, Translate&& physical) {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&](const uint8_t* p, uint32_t size) {
    if (!p || !size) return;
    for (uint32_t k = 0; k < 32; k++) {
      uint32_t at = uint32_t(uint64_t(size) * k / 32);
      for (uint32_t b = 0; b < 16 && at + b < size; b++) h = (h ^ p[at + b]) * 1099511628211ull;
    }
  };
  if (d.is_inline) return h;
  uint32_t first = d.start, last = d.start + d.count;  // vertex range [first, last)
  if (d.indexed && !d.inline_index_size) {
    uint32_t isz = d.index32 ? 4 : 2;
    if (uint64_t(d.start + d.count) * isz > d.index_size) return h;
    const uint8_t* ip = physical(d.index_address);
    if (!ip) return h;
    ip += size_t(d.start) * isz;
    mix(ip, d.count * isz);
    first = ~0u, last = 0;
    for (uint32_t i = 0; i < d.count; i++) {
      uint32_t v = isz == 4 ? (uint32_t(ip[4 * i]) << 24 | uint32_t(ip[4 * i + 1]) << 16 | uint32_t(ip[4 * i + 2]) << 8 | ip[4 * i + 3])
                            : (uint32_t(ip[2 * i]) << 8 | ip[2 * i + 1]);
      if (d.index32 || v != 0xFFFF) first = std::min(first, v), last = std::max(last, v + 1);
    }
    if (first >= last) return h;
    first += uint32_t(d.base_vertex), last += uint32_t(d.base_vertex);
  }
  for (const auto& s : d.streams) {
    if (!s.address || !s.stride) continue;
    uint64_t lo = s.offset + uint64_t(first) * s.stride, hi = s.offset + uint64_t(last) * s.stride;
    if (hi > s.size || lo >= hi) continue;
    mix(physical(s.address) + lo, uint32_t(hi - lo));
  }
  return h;
}

struct ClearCommand {
  uint32_t flags = 0, color = 0, stencil = 0;
  float z = 1.0f;
  uint32_t regs = 0;  // arena offset of the register shadow (which RT is bound)
  // D3DRECTs passed to Clear (x1, y1, x2, y2); none: the whole viewport. The phone pass clears
  // only its corner of the screen this way.
  static constexpr uint32_t kMaxRects = 8;
  uint32_t rect_count = 0;
  int32_t rects[kMaxRects][4] = {};
};

struct ResolveCommand {
  uint32_t flags = 0, dest_texture = 0, regs = 0;
  uint32_t source_rect[4] = {};  // x1, y1, x2, y2 when has_rect
  bool has_rect = false;
  uint32_t dest_point[2] = {};  // destination x, y when has_point
  bool has_point = false;
  float clear_color[4] = {};  // for D3DRESOLVE_CLEARRENDERTARGET
  float clear_z = 0.0f;       // for D3DRESOLVE_CLEARDEPTHSTENCIL
  uint32_t dest_level = 0, dest_face = 0;  // mip level and cube face / array slice
  uint32_t dest_words[13] = {};  // dest texture object header + fetch constant (layout check)
  bool light_fill = false;
  uint32_t dest_bytes = 0, dest_epoch = 0, dest_pages = 0;
};

// D3D occlusion query Issue(BEGIN / END). The native renderer counts the samples the draws between
// them pass and publishes the count for the guest's GetData (see PublishQueryResult).
struct QueryCommand {
  uint32_t query = 0;   // guest D3DQuery object
  uint32_t serial = 0;  // which END of that query (counts per query object)
  bool begin = false;
};

struct Command {
  CommandKind kind;
  uint32_t index;  // into the per-kind vector
  // Guest physical PM4 write address when captured: inside a D3D command buffer while the game
  // records one (see OnCommandBufferRun); 0 for commands replayed from a recorded buffer.
  uint32_t pm4 = 0;
  uint8_t draw_list = kNoDrawList;
};

// Append-only bytes for one frame, addressed by offset. The bytes live in blocks of whole megabytes
// that are never moved or copied: an offset is a megabyte slot and a place inside it, and a piece
// larger than a megabyte gets a block of its own that spans several slots. Blocks are kept between
// frames (Recycle), so a steady frame asks the allocator for nothing.
inline std::atomic<uint64_t> g_arena_grows{0}, g_arena_grow_bytes{0};  // stats: blocks asked for, their bytes
inline std::atomic<size_t> g_arena_largest_block{0};                    // stats: largest block asked for
// Most bytes a frame put in an arena of each kind.
inline std::atomic<size_t> g_arena_peak{0}, g_fence_arena_peak{0};
inline std::atomic<int64_t> g_arena_bytes{0}, g_arena_count{0};
inline std::atomic<uint32_t> g_writeback_epoch{0};

class ByteArena {
 public:
  static constexpr uint32_t kSlotShift = 20;
  static constexpr size_t kSlot = size_t(1) << kSlotShift;
  struct Position {
    uint32_t next = 0;
    size_t room = 0, size = 0, taken = 0;
  };

  ByteArena() = default;
  explicit ByteArena(std::atomic<size_t>* peak) : peak_(peak) {}
  ByteArena(ByteArena&& o) noexcept { Take(o); }
  ByteArena& operator=(ByteArena&& o) noexcept {
    if (this != &o) {
      Release();
      Take(o);
    }
    return *this;
  }
  ~ByteArena() { Release(); }
  uint8_t* At(uint32_t offset) { return slots_[offset >> kSlotShift] + (offset & (kSlot - 1)); }
  const uint8_t* At(uint32_t offset) const { return slots_[offset >> kSlotShift] + (offset & (kSlot - 1)); }
  size_t size() const { return at_.size; }
  void clear() { Rewind({}); }
  Position Mark() const { return at_; }
  void Rewind(const Position& mark) {
    for (; taken_.size() > mark.taken; taken_.pop_back()) {
      Block& block = blocks_[taken_.back()];
      block.taken = false;
      slots_.resize(slots_.size() - block.slots);
    }
    at_ = mark;
  }
  void Recycle() {
    for (size_t peak = peak_->load(); at_.size > peak && !peak_->compare_exchange_weak(peak, at_.size);) {}
    recent_ = std::max(slots_.size() << kSlotShift, recent_ - recent_ / 32);
    if (held_ > 2 * recent_ + kSlot) {
      const size_t keep = (recent_ + recent_ / 4 + kSlot - 1) & ~(kSlot - 1);
      for (size_t i = blocks_.size(); i-- > 0 && held_ > keep;) {
        if (blocks_[i].taken) continue;
        const size_t bytes = size_t(blocks_[i].slots) << kSlotShift;
        blocks_.erase(blocks_.begin() + ptrdiff_t(i));
        held_ -= bytes;
        g_arena_bytes -= int64_t(bytes);
      }
      if (!held_) g_arena_count--;
    }
    for (Block& block : blocks_) block.taken = false;
    taken_.clear();
    slots_.clear();
    at_ = {};
    refused_ = ~size_t(0);
  }
  uint8_t* Grow(size_t n, uint32_t* at) {
    if (n > at_.room || !at_.room) Extend(std::max<size_t>(n, 1));
    *at = at_.next;
    at_.next += uint32_t(n);
    at_.room -= n;
    at_.size += n;
    return At(*at);
  }

 private:
  struct Block {
    std::unique_ptr<uint8_t[]> bytes;
    uint32_t slots = 0;
    bool taken = false;
  };
  void Extend(size_t n) {
    const uint32_t slots = uint32_t((n + kSlot - 1) >> kSlotShift);
    size_t pick = blocks_.size();
    for (size_t i = 0; i < blocks_.size(); i++) {
      const Block& block = blocks_[i];
      if (block.taken || block.slots < slots) continue;
      if (pick == blocks_.size() || block.slots < blocks_[pick].slots) pick = i;
    }
    const size_t bytes = size_t(slots) << kSlotShift;
    if (pick == blocks_.size() && bytes >= refused_) throw std::bad_alloc();
    taken_.reserve(taken_.size() + 1);
    slots_.reserve(slots_.size() + (pick == blocks_.size() ? slots : blocks_[pick].slots));
    if (pick == blocks_.size()) {
      blocks_.reserve(blocks_.size() + 1);
      g_arena_grows++, g_arena_grow_bytes += bytes;
      for (size_t most = g_arena_largest_block.load(); bytes > most && !g_arena_largest_block.compare_exchange_weak(most, bytes);) {}
      try {
        blocks_.push_back({std::make_unique_for_overwrite<uint8_t[]>(bytes), slots, false});
      } catch (const std::bad_alloc&) {
        refused_ = bytes;
        throw;
      }
      if (!held_) g_arena_count++;
      held_ += bytes;
      g_arena_bytes += int64_t(bytes);
    }
    Block& block = blocks_[pick];
    block.taken = true;
    taken_.push_back(uint32_t(pick));
    at_.next = uint32_t(slots_.size() << kSlotShift);
    at_.room = size_t(block.slots) << kSlotShift;
    at_.taken = taken_.size();
    for (uint32_t i = 0; i < block.slots; i++) slots_.push_back(block.bytes.get() + (size_t(i) << kSlotShift));
  }
  void Take(ByteArena& o) {
    blocks_ = std::move(o.blocks_), slots_ = std::move(o.slots_), taken_ = std::move(o.taken_);
    at_ = o.at_, held_ = o.held_, recent_ = o.recent_, refused_ = o.refused_, peak_ = o.peak_;
    o.blocks_.clear(), o.slots_.clear(), o.taken_.clear();
    o.at_ = {}, o.held_ = o.recent_ = 0, o.refused_ = ~size_t(0);
  }
  void Release() {
    if (held_) g_arena_bytes -= int64_t(held_), g_arena_count--;
  }
  std::vector<Block> blocks_;
  std::vector<uint8_t*> slots_;
  std::vector<uint32_t> taken_;
  Position at_;
  size_t held_ = 0, recent_ = 0, refused_ = ~size_t(0);
  std::atomic<size_t>* peak_ = &g_arena_peak;
};

struct FramePacket {
  uint64_t index = 0;
  std::vector<Command> commands;
  std::vector<DrawCommand> draws;
  std::vector<ClearCommand> clears;
  std::vector<ResolveCommand> resolves;
  std::vector<QueryCommand> queries;
  ByteArena arena;
  // Draw data the command processor copied at GPU fences (capture.cpp ApplyFenceCopies): handed
  // over whole, addressed with kFenceBit set in the offset.
  ByteArena fence_arena{&g_fence_arena_peak};
  static constexpr uint32_t kFenceBit = 0x80000000u;
  uint32_t front_buffer = 0;  // guest texture object passed to Swap
  uint32_t end_fence = 0;  // the device's next GPU fence value at Swap: every fence below it was issued in the frame

  uint32_t Push(const void* data, uint32_t size) {
    uint32_t at;
    std::memcpy(arena.Grow(size, &at), data, size);
    return at;
  }
  // Empties the packet but keeps every buffer's capacity for the next frame.
  void Clear() {
    index = 0;
    commands.clear();
    draws.clear();
    clears.clear();
    resolves.clear();
    queries.clear();
    arena.Recycle();
    fence_arena.Recycle();
    front_buffer = 0;
    end_fence = 0;
  }
  const uint8_t* At(uint32_t offset) const {
    return offset & kFenceBit ? fence_arena.At(offset & ~kFenceBit) : arena.At(offset);
  }
};

}  // namespace gtav::native
