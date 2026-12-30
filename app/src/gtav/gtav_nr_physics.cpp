#include "gtav_nr_physics.h"

#include "gtav_nr_physics_math.h"
#include "gtav_race.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>

REXCVAR_DECLARE(bool, gtav_native_rewrites);
REXCVAR_DEFINE_BOOL(gtav_nr_physics_octree, true, "GTAV",
                    "Native physics octree iterator: the objects of a leaf and the children of a node are tested four "
                    "at a time against a sphere, a segment or a swept sphere");
REXCVAR_DEFINE_INT32(gtav_nr_physics_check, 0, "GTAV",
                     "Every Nth call of a native physics function also runs the original and compares the results "
                     "(0 = off)");

#if defined(__aarch64__)
#define GTAV_PHYSICS_HOOK(NAME, HIGH, LOW) \
  REX_EXTERN(sub_##HIGH##LOW);             \
  static PPCFunc* const NAME = sub_##HIGH##LOW;
GTAV_PHYSICS_HOOK(kOctreeNextHook, 833D, 1CF0)
GTAV_PHYSICS_HOOK(kOctreeFirstHook, 833D, 2A28)
#undef GTAV_PHYSICS_HOOK

namespace gtav::physics {
namespace {

inline bool On(bool key) { return key && REXCVAR_GET(gtav_native_rewrites); }

using Native = bool (*)(PPCContext&, uint8_t*);

struct Tally {
  const char* name;
  std::atomic<uint64_t> checked{0}, wrong{0};
};

bool Due() {
  const int32_t every = REXCVAR_GET(gtav_nr_physics_check);
  if (every <= 0) [[likely]] return false;
  static thread_local uint32_t tick;
  return ++tick % uint32_t(every) == 0;
}

void Judge(Tally& t, bool same, const PPCContext& ctx, uint64_t mine, const char* part) {
  const uint64_t n = t.checked.fetch_add(1, std::memory_order_relaxed) + 1;
  const uint64_t bad = t.wrong.fetch_add(!same, std::memory_order_relaxed) + !same;
  if (!same && bad <= 32)
    REXLOG_WARN("[nr-physics] {} MISMATCH on check {}: {}, r3 {:X} native {:X}", t.name, n, part, ctx.r3.u64, mine);
  if ((n & (n - 1)) == 0) REXLOG_INFO("[nr-physics] {} {} checked, {} mismatches", t.name, n, bad);
}

constexpr uint32_t kNone = 0xFFFF;
constexpr uint32_t kOutside = 8191;
constexpr uint32_t kObjectBytes = 32;
constexpr uint32_t kNodeBytes = 48;

enum Shape : uint32_t { kSphere = 0, kSegment = 1, kSweptSphere = 3 };

constexpr uint32_t kMargin = 0x358637BDu;
constexpr uint32_t kShortest = 0x2B8CBCCCu;

struct Octree {
  uint8_t* base;
  PPCContext* ctx;
  uint8_t* it;
  uint32_t it_guest;
  const uint8_t* objects;
  const uint8_t* nodes;
  uint32_t outside;
  uint64_t need;
  uint32_t reject;
  uint32_t states;
  bool exact;

  V3 a;
  V3 along;
  V inverse;
  Mask lasts;
  V radius;
  V3 b;
  V3 grow;
  std::array<uint8_t, 32> open;
  uint32_t known;
};

inline uint64_t Get64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return __builtin_bswap64(v);
}

inline V4 LoadFour(const uint8_t* const* p, uint32_t at) {
  return Transpose(LoadV(p[0] + at), LoadV(p[1] + at), LoadV(p[2] + at), LoadV(p[3] + at));
}

template <Shape S>
inline Mask TouchObjects(const Octree& o, const uint8_t* const* p) {
  const V4 c = LoadFour(p, 0);
  if constexpr (S == kSphere) {
    const V r = vaddq_f32(o.radius, c.w);
    const V3 d{vsubq_f32(o.a.x, c.x), vsubq_f32(o.a.y, c.y), vsubq_f32(o.a.z, c.z)};
    return vcgtq_f32(vmulq_f32(r, r), SumSquares(d));
  } else {
    const V px = vmulq_f32(o.along.x, vsubq_f32(c.x, o.a.x));
    const V py = vmulq_f32(o.along.y, vsubq_f32(c.y, o.a.y));
    const V pz = vmulq_f32(o.along.z, vsubq_f32(c.z, o.a.z));
    const V part = vmulq_f32(vaddq_f32(pz, vaddq_f32(px, py)), o.inverse);
    const V t = Floats(vandq_u32(Bits(vminq_f32(vmaxq_f32(part, Splat(0.0f)), Splat(1.0f))), o.lasts));
    const V3 d{vsubq_f32(c.x, Fma(o.along.x, t, o.a.x)), vsubq_f32(c.y, Fma(o.along.y, t, o.a.y)),
               vsubq_f32(c.z, Fma(o.along.z, t, o.a.z))};
    const V r = S == kSweptSphere ? vaddq_f32(o.radius, c.w) : c.w;
    return vcgeq_f32(vmulq_f32(r, r), SumSquares(d));
  }
}

inline Mask SegmentMeetsBox(const V3& p, const V3& q, const V3& size) {
  const V half = Splat(0.5f), zero = Splat(0.0f), margin = SplatBits(kMargin);
  const V3 e{vaddq_f32(size.x, margin), vaddq_f32(size.y, margin), vaddq_f32(size.z, margin)};
  const V3 m{vmulq_f32(vaddq_f32(p.x, q.x), half), vmulq_f32(vaddq_f32(p.y, q.y), half),
             vmulq_f32(vaddq_f32(p.z, q.z), half)};
  const V3 h{vmulq_f32(vaddq_f32(vsubq_f32(zero, p.x), q.x), half), vmulq_f32(vaddq_f32(vsubq_f32(zero, p.y), q.y), half),
             vmulq_f32(vaddq_f32(vsubq_f32(zero, p.z), q.z), half)};
  const V3 g{vabsq_f32(h.x), vabsq_f32(h.y), vabsq_f32(h.z)};
  Mask apart = vcgtq_f32(vabsq_f32(m.x), vaddq_f32(e.x, g.x));
  apart = vorrq_u32(apart, vcgtq_f32(vabsq_f32(m.y), vaddq_f32(e.y, g.y)));
  apart = vorrq_u32(apart, vcgtq_f32(vabsq_f32(m.z), vaddq_f32(e.z, g.z)));
  const V cx = Fnms(m.y, h.z, vmulq_f32(h.y, m.z));
  const V cy = Fnms(m.z, h.x, vmulq_f32(h.z, m.x));
  const V cz = Fnms(m.x, h.y, vmulq_f32(h.x, m.y));
  apart = vorrq_u32(apart, vcgtq_f32(vabsq_f32(cx), Fma(e.y, g.z, vmulq_f32(e.z, g.y))));
  apart = vorrq_u32(apart, vcgtq_f32(vabsq_f32(cy), Fma(e.x, g.z, vmulq_f32(e.z, g.x))));
  apart = vorrq_u32(apart, vcgtq_f32(vabsq_f32(cz), Fma(e.x, g.y, vmulq_f32(e.y, g.x))));
  return vmvnq_u32(apart);
}

template <Shape S>
inline Mask TouchNodes(const Octree& o, const uint8_t* const* p) {
  const V4 c = LoadFour(p, 32);
  const V w = vaddq_f32(c.w, c.w);
  if constexpr (S == kSphere) {
    const V3 d{vsubq_f32(o.a.x, c.x), vsubq_f32(o.a.y, c.y), vsubq_f32(o.a.z, c.z)};
    const V reach = Fma(w, o.grow.x, o.radius), side = vaddq_f32(o.radius, w);
    const Mask far = vcgeq_f32(SumSquares(d), vmulq_f32(reach, reach));
    const Mask near = vandq_u32(vcgtq_f32(side, vabsq_f32(d.x)),
                                vandq_u32(vcgtq_f32(side, vabsq_f32(d.y)), vcgtq_f32(side, vabsq_f32(d.z))));
    return vbicq_u32(near, far);
  } else if constexpr (S == kSegment) {
    const V3 p0{vsubq_f32(o.a.x, c.x), vsubq_f32(o.a.y, c.y), vsubq_f32(o.a.z, c.z)};
    const V3 p1{vsubq_f32(o.b.x, c.x), vsubq_f32(o.b.y, c.y), vsubq_f32(o.b.z, c.z)};
    return SegmentMeetsBox(p0, p1, {w, w, w});
  } else {
    const V half = Splat(0.5f);
    const V3 lo{vsubq_f32(c.x, w), vsubq_f32(c.y, w), vsubq_f32(c.z, w)};
    const V3 hi{vaddq_f32(c.x, w), vaddq_f32(c.y, w), vaddq_f32(c.z, w)};
    const V3 m{vmulq_f32(half, vaddq_f32(lo.x, hi.x)), vmulq_f32(half, vaddq_f32(lo.y, hi.y)),
               vmulq_f32(half, vaddq_f32(lo.z, hi.z))};
    const V3 size{Fma(half, vsubq_f32(hi.x, lo.x), o.grow.x), Fma(half, vsubq_f32(hi.y, lo.y), o.grow.y),
                  Fma(half, vsubq_f32(hi.z, lo.z), o.grow.z)};
    const V3 p0{vsubq_f32(o.a.x, m.x), vsubq_f32(o.a.y, m.y), vsubq_f32(o.a.z, m.z)};
    const V3 p1{vsubq_f32(o.b.x, m.x), vsubq_f32(o.b.y, m.y), vsubq_f32(o.b.z, m.z)};
    return SegmentMeetsBox(p0, p1, size);
  }
}

template <Shape S>
inline uint32_t OpenChildren(const Octree& o, const uint8_t* node, uint32_t first) {
  std::array<const uint8_t*, 12> child;
  std::array<uint8_t, 12> place;
  uint32_t n = 0;
  for (uint32_t i = first; i < 8; ++i) {
    const uint32_t id = Get16(node + 2 * i);
    child[n] = o.nodes + id * kNodeBytes;
    place[n] = uint8_t(i);
    n += id != kNone;
  }
  uint32_t open = 0;
  for (uint32_t k = 0; k < n; k += 4) {
    const uint32_t here = std::min(n - k, 4u);
    for (uint32_t j = here; j < 4; ++j) child[k + j] = child[k];
    uint32_t hit = LaneBits(TouchNodes<S>(o, child.data() + k)) & ((1u << here) - 1);
    for (; hit; hit &= hit - 1) open |= 1u << place[k + uint32_t(std::countr_zero(hit))];
  }
  return open;
}

inline uint32_t StateBit(uint32_t word) {
  const uint32_t tag = word & 3;
  return 1 + ((3 * tag) >> 1);
}

uint32_t ScanExact(Octree& o, uint32_t id) {
  PPCContext& ctx = *o.ctx;
  const uint64_t sp = ctx.r1.u64;
  ctx.r1.u64 = sp - 256;
  do {
    const uint8_t* object = o.objects + id * kObjectBytes;
    const uint32_t word = Get(object + 28);
    ctx.r3.u64 = o.it_guest;
    ctx.r4.u64 = word & ~15u;
    ctx.r5.u64 = Get(object + 20);
    ctx.r6.u64 = Get(object + 16);
    ctx.r7.u64 = StateBit(word);
    TouchExact(ctx, o.base);
    if (ctx.r3.u8) break;
    id = Get16(object + 24);
  } while (id != kNone);
  ctx.r1.u64 = sp;
  return id;
}

template <Shape S>
inline uint32_t Scan(Octree& o, uint32_t id) {
  if (o.exact) [[unlikely]] return ScanExact(o, id);
  std::array<const uint8_t*, 5> object;
  std::array<uint32_t, 5> name;
  do {
    uint32_t n = 0;
    do {
      const uint8_t* p = o.objects + id * kObjectBytes;
      const uint64_t kinds = Get64(p + 16);
      const uint64_t both = kinds & o.need;
      const uint32_t state = o.states >> (p[31] & 3);
      object[n] = p;
      name[n] = id;
      n += (state & 1) & uint32_t(uint32_t(both) != 0) & uint32_t((both >> 32) != 0) &
           uint32_t((uint32_t(kinds) & o.reject) == 0);
      id = Get16(p + 24);
    } while (id != kNone && n < 4);
    if (!n) continue;
    for (uint32_t j = n; j < 4; ++j) object[j] = object[0];
    const uint32_t hit = LaneBits(TouchObjects<S>(o, object.data())) & ((1u << n) - 1);
    if (hit) return name[uint32_t(std::countr_zero(hit))];
  } while (id != kNone);
  return kNone;
}

template <Shape S>
uint32_t NextLeaf(Octree& o) {
  uint8_t* const it = o.it;
  int32_t depth = int32_t(Get(it + 172));
  uint32_t at = Get16(it + 116 + 2 * depth);
  if (at == kOutside) return kNone;
  const uint8_t* node = o.nodes + at * kNodeBytes;
  uint32_t open = node[22] ? OpenChildren<S>(o, node, 0) : 0;
  for (;;) {
    while (!open) {
      if (--depth < 0) {
        if (o.outside == kNone) {
          Put(it + 172, uint32_t(depth));
          return kNone;
        }
        Put16(it + 116, kOutside);
        Put(it + 172, 0);
        return kOutside;
      }
      const uint32_t first = it[154 + depth] + 1u;
      if (first == 8) continue;
      node = o.nodes + Get16(it + 116 + 2 * depth) * kNodeBytes;
      if (!node[22]) continue;
      open = o.known >> depth & 1 ? o.open[uint32_t(depth) & 31] & (0xFFu << first) : OpenChildren<S>(o, node, first);
    }
    const uint32_t i = uint32_t(std::countr_zero(open));
    o.open[uint32_t(depth) & 31] = uint8_t(open);
    o.known |= 1u << depth;
    it[154 + depth] = uint8_t(i);
    ++depth;
    o.known &= ~(1u << depth);
    const uint32_t id = Get16(node + 2 * i);
    Put16(it + 116 + 2 * depth, id);
    node = o.nodes + id * kNodeBytes;
    if (node[23]) {
      Put(it + 172, uint32_t(depth));
      return id;
    }
    open = OpenChildren<S>(o, node, 0);
  }
}

template <Shape S>
uint32_t FirstLeaf(Octree& o) {
  std::array<const uint8_t*, 4> root;
  root.fill(o.nodes);
  if (LaneBits(TouchNodes<S>(o, root.data())) & 1) {
    Put(o.it + 172, 0);
    Put16(o.it + 116, 0);
    return o.nodes[23] ? 0 : NextLeaf<S>(o);
  }
  if (o.outside == kNone) {
    Put(o.it + 172, 0xFFFFFFFFu);
    return kNone;
  }
  Put(o.it + 172, 0);
  Put16(o.it + 116, kOutside);
  return kOutside;
}

template <Shape S, bool Restart>
uint64_t Walk(Octree& o) {
  uint32_t leaf;
  if constexpr (Restart) {
    leaf = FirstLeaf<S>(o);
  } else {
    const uint32_t next = Get16(o.objects + Get16(o.it + 114) * kObjectBytes + 24);
    if (next != kNone) {
      const uint32_t id = Scan<S>(o, next);
      if (id != kNone) {
        Put16(o.it + 114, id);
        return id;
      }
    }
    leaf = NextLeaf<S>(o);
  }
  while (leaf != kNone) {
    const uint32_t first = leaf == kOutside ? o.outside : Get16(o.nodes + leaf * kNodeBytes + 24);
    const uint32_t id = Scan<S>(o, first);
    if (id != kNone) {
      Put16(o.it + 114, id);
      return id;
    }
    Put16(o.it + 114, first);
    leaf = NextLeaf<S>(o);
  }
  return ~uint64_t(0);
}

template <bool Restart>
bool Iterate(PPCContext& ctx, uint8_t* base) {
  const uint32_t self = ctx.r3.u32, cursor = ctx.r4.u32;
  uint8_t* const it = Host(base, cursor);
  const uint8_t* const level = Host(base, self);
  const uint32_t shape = Get(it + 80);
  const uint32_t objects = Get(level + 80), nodes = Get(level + 108);
  if ((shape != kSphere && shape != kSegment && shape != kSweptSphere) || ((objects | nodes | cursor) & 15)) return false;
  if constexpr (!Restart) {
    if (Get(it + 172) > 17) return false;
  }
  ctx.fpscr.enableFlushMode();
  Octree o;
  o.base = base;
  o.ctx = &ctx;
  o.it = it;
  o.it_guest = cursor;
  o.objects = Host(base, objects);
  o.nodes = Host(base, nodes);
  o.outside = Get16(level + 112);
  o.need = uint64_t(Get(it + 104)) << 32 | Get(it + 96);
  o.reject = Get(it + 100);
  const uint32_t states = Get(it + 108);
  o.states = 0;
  for (uint32_t tag = 0; tag < 4; ++tag) o.states |= uint32_t((StateBit(tag) & states) != 0) << tag;
  o.exact = it[113] != 0;
  o.known = 0;
  const V start = LoadV(it);
  o.a = Splat3(start);
  uint64_t found;
  if (shape == kSphere) {
    const uint8_t* const masks = Host(base, kLaneMasks);
    o.radius = LoadV(it + 16);
    const V stretch = LoadV(Host(base, kDiagonal));
    const Mask ones = vld1q_u32(reinterpret_cast<const uint32_t*>(masks + 32));
    const V last = LoadV(masks);
    if (!Uniform(o.radius) || !Uniform(vcopyq_laneq_f32(stretch, 3, stretch, 0)) ||
        vminvq_u32(vceqq_u32(ones, vsetq_lane_u32(0, vdupq_n_u32(~0u), 3))) == 0 ||
        (vgetq_lane_u64(vreinterpretq_u64_f32(last), 0) | vgetq_lane_u32(Bits(last), 2)) != 0 ||
        !(vgetq_lane_f32(last, 3) > 0.0f))
      return false;
    o.grow.x = vdupq_laneq_f32(stretch, 0);
    found = Walk<kSphere, Restart>(o);
  } else {
    V end = LoadV(it + 16);
    if (shape == kSweptSphere) {
      end = Fma(end, LoadV(it + 32), start);
      o.radius = LoadV(it + 48);
      if (!Uniform(o.radius)) return false;
      o.grow = Splat3(vaddq_f32(o.radius, SplatBits(Get(Host(base, kSkin)))));
    }
    o.b = Splat3(end);
    const V along = vsubq_f32(end, start);
    const V length = Dot3(along, along);
    const V guess = Reciprocal(length);
    o.inverse = Fma(guess, Fnms(length, guess, Splat(1.0f)), guess);
    o.along = Splat3(along);
    o.lasts = vcgtq_f32(length, SplatBits(kShortest));
    found = shape == kSegment ? Walk<kSegment, Restart>(o) : Walk<kSweptSphere, Restart>(o);
  }
  banjo::hot::Card(base, cursor + 114, 62);
  ctx.r3.u64 = found;
  return true;
}

[[gnu::noinline]] bool CheckCursor(Tally& t, PPCContext& ctx, uint8_t* base, Native native, PPCFunc* original) {
  constexpr uint32_t kCursor = 176;
  uint8_t* const it = Host(base, ctx.r4.u32);
  uint8_t before[kCursor], after[kCursor];
  std::memcpy(before, it, kCursor);
  PPCContext mine = ctx;
  if (!native(mine, base)) return false;
  ctx.fpscr.csr = mine.fpscr.csr;
  std::memcpy(after, it, kCursor);
  std::memcpy(it, before, kCursor);
  rex::ppc::CallGuest(original, ctx, base);
  Judge(t, mine.r3.u64 == ctx.r3.u64 && std::memcmp(after, it, kCursor) == 0, ctx, mine.r3.u64, "cursor");
  return true;
}

}  // namespace

bool OctreeNext(PPCContext& ctx, uint8_t* base) {
  static Tally tally{"octree next"};
  if (!On(REXCVAR_GET(gtav_nr_physics_octree))) return false;
  if (Due()) [[unlikely]] return CheckCursor(tally, ctx, base, Iterate<false>, kOctreeNext);
  if (REXCVAR_GET(gtav_nr_race)) [[unlikely]] {
    static Race race{"octree next", "the copy", Race::kWall};
    return race.Run(ctx, base, kOctreeNextHook, Iterate<false>);
  }
  return Iterate<false>(ctx, base);
}

bool OctreeFirst(PPCContext& ctx, uint8_t* base) {
  static Tally tally{"octree first"};
  if (!On(REXCVAR_GET(gtav_nr_physics_octree))) return false;
  if (Due()) [[unlikely]] return CheckCursor(tally, ctx, base, Iterate<true>, kOctreeFirst);
  if (REXCVAR_GET(gtav_nr_race)) [[unlikely]] {
    static Race race{"octree first", "the copy", Race::kWall};
    return race.Run(ctx, base, kOctreeFirstHook, Iterate<true>);
  }
  return Iterate<true>(ctx, base);
}

}  // namespace gtav::physics
#else
namespace gtav::physics {

bool OctreeNext(PPCContext&, uint8_t*) { return false; }
bool OctreeFirst(PPCContext&, uint8_t*) { return false; }

}  // namespace gtav::physics
#endif
