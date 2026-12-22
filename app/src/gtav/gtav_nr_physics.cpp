#include "gtav_nr_physics.h"

#include "gtav_nr_physics_math.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <vector>

REXCVAR_DECLARE(bool, gtav_native_rewrites);
REXCVAR_DEFINE_BOOL(gtav_nr_physics_octree, true, "GTAV",
                    "Native physics octree iterator: the objects of a leaf and the children of a node are tested four "
                    "at a time against a sphere, a segment or a swept sphere");
REXCVAR_DEFINE_BOOL(gtav_nr_physics_bvh, true, "GTAV",
                    "Native query of a quantized bounding volume tree with a segment or a swept sphere, four nodes at "
                    "a time");
REXCVAR_DEFINE_BOOL(gtav_nr_physics_box, true, "GTAV",
                    "Native walk of a quantized bounding volume tree with an oriented box or the boxes of a compound "
                    "body: the place of each part is worked out once a call");
REXCVAR_DEFINE_BOOL(gtav_nr_physics_impulse, true, "GTAV",
                    "Native propagation of an impulse through the joints of an articulated body, the running impulse "
                    "kept in registers from joint to joint");
REXCVAR_DEFINE_INT32(gtav_nr_physics_check, 0, "GTAV",
                     "Every Nth call of a native physics function also runs the original and compares the results "
                     "(0 = off)");

#if defined(__aarch64__)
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

struct Tree {
  const uint8_t* nodes;
  const uint8_t* parts;
  uint32_t count;
};

struct Probe {
  V3 scale, shift;
  V3 middle, half, reach;
  V3 grow;
  int16x4_t lo[3], hi[3];
};

struct Hits {
  uint8_t* list;
  uint32_t room;
  uint32_t used;
};

struct Boxes {
  int16x4_t lo[3], hi[3];
  uint16x4_t first, tail;
};

inline Boxes LoadBoxes(const uint8_t* p) {
  const uint16x8x4_t w = vld4q_u16(reinterpret_cast<const uint16_t*>(p));
  const uint16x8_t a = vreinterpretq_u16_u8(vrev16q_u8(vreinterpretq_u8_u16(w.val[0])));
  const uint16x8_t b = vreinterpretq_u16_u8(vrev16q_u8(vreinterpretq_u8_u16(w.val[1])));
  const uint16x8_t c = vreinterpretq_u16_u8(vrev16q_u8(vreinterpretq_u8_u16(w.val[2])));
  const uint16x8_t d = vreinterpretq_u16_u8(vrev16q_u8(vreinterpretq_u8_u16(w.val[3])));
  Boxes x;
  x.lo[0] = vreinterpret_s16_u16(vmovn_u32(vreinterpretq_u32_u16(a)));
  x.hi[1] = vreinterpret_s16_u16(vshrn_n_u32(vreinterpretq_u32_u16(a), 16));
  x.lo[1] = vreinterpret_s16_u16(vmovn_u32(vreinterpretq_u32_u16(b)));
  x.hi[2] = vreinterpret_s16_u16(vshrn_n_u32(vreinterpretq_u32_u16(b), 16));
  x.lo[2] = vreinterpret_s16_u16(vmovn_u32(vreinterpretq_u32_u16(c)));
  x.first = vshrn_n_u32(vreinterpretq_u32_u16(c), 16);
  x.hi[0] = vreinterpret_s16_u16(vmovn_u32(vreinterpretq_u32_u16(d)));
  x.tail = vshrn_n_u32(vreinterpretq_u32_u16(d), 16);
  return x;
}

template <bool Swept>
inline Mask Meet(const Probe& q, const Boxes& x) {
  const auto place = [](int16x4_t v, V scale, V shift) { return Fma(vcvtq_f32_s32(vmovl_s16(v)), scale, shift); };
  const V3 lo{place(x.lo[0], q.scale.x, q.shift.x), place(x.lo[1], q.scale.y, q.shift.y),
              place(x.lo[2], q.scale.z, q.shift.z)};
  const V3 hi{place(x.hi[0], q.scale.x, q.shift.x), place(x.hi[1], q.scale.y, q.shift.y),
              place(x.hi[2], q.scale.z, q.shift.z)};
  const V3 d{vsubq_f32(q.middle.x, vaddq_f32(hi.x, lo.x)), vsubq_f32(q.middle.y, vaddq_f32(hi.y, lo.y)),
             vsubq_f32(q.middle.z, vaddq_f32(hi.z, lo.z))};
  V3 e{vsubq_f32(hi.x, lo.x), vsubq_f32(hi.y, lo.y), vsubq_f32(hi.z, lo.z)};
  if constexpr (Swept) e = {vaddq_f32(e.x, q.grow.x), vaddq_f32(e.y, q.grow.y), vaddq_f32(e.z, q.grow.z)};
  Mask apart = vcgtq_f32(vabsq_f32(d.x), vaddq_f32(q.reach.x, e.x));
  apart = vorrq_u32(apart, vcgtq_f32(vabsq_f32(d.y), vaddq_f32(q.reach.y, e.y)));
  apart = vorrq_u32(apart, vcgtq_f32(vabsq_f32(d.z), vaddq_f32(q.reach.z, e.z)));
  const V cx = Fnms(q.half.y, d.z, vmulq_f32(d.y, q.half.z));
  const V cy = Fnms(q.half.z, d.x, vmulq_f32(d.z, q.half.x));
  const V cz = Fnms(q.half.x, d.y, vmulq_f32(d.x, q.half.y));
  apart = vorrq_u32(apart, vcgtq_f32(vabsq_f32(cx), Fma(e.z, q.reach.y, vmulq_f32(e.y, q.reach.z))));
  apart = vorrq_u32(apart, vcgtq_f32(vabsq_f32(cy), Fma(e.x, q.reach.z, vmulq_f32(e.z, q.reach.x))));
  apart = vorrq_u32(apart, vcgtq_f32(vabsq_f32(cz), Fma(e.y, q.reach.x, vmulq_f32(e.x, q.reach.y))));
  return vmvnq_u32(apart);
}

inline void Report(Hits& out, uint32_t first, uint32_t count) {
  const uint32_t n = std::min(count, out.room > out.used ? out.room - out.used : 0u);
  for (uint32_t k = 0; k < n; ++k) Put16(out.list + 2 * (out.used + k), first + k);
  out.used += n;
}

template <bool Swept>
void Descend(const Tree& t, const Probe& q, Hits& out, uint32_t at, uint32_t end) {
  alignas(16) uint8_t rest[64];
  while (at < end) {
    const uint8_t* p = t.nodes + at * 16;
    const uint32_t here = std::min(end - at, 4u);
    if (here < 4) {
      std::memcpy(rest, p, here * 16);
      p = rest;
    }
    const Boxes x = LoadBoxes(p);
    const uint32_t meet = LaneBits(Meet<Swept>(q, x));
    const uint64_t first = vget_lane_u64(vreinterpret_u64_u16(x.first), 0);
    const uint64_t tail = vget_lane_u64(vreinterpret_u64_u16(x.tail), 0);
    uint32_t i = 0;
    do {
      const uint32_t name = uint32_t(first >> (16 * i)) & 0xFFFF, count = uint32_t(tail >> (16 * i + 8)) & 0xFF;
      const bool hit = meet >> i & 1;
      if (count) {
        if (hit) Report(out, name, count);
        ++i;
      } else {
        i += hit ? 1 : name;
      }
    } while (i < here);
    at += i;
  }
}

template <bool Swept>
void Query(const Tree& t, const Probe& q, Hits& out) {
  alignas(16) uint8_t rest[64];
  for (uint32_t k = 0; k < t.count; k += 4) {
    const uint8_t* p = t.parts + k * 16;
    const uint32_t here = std::min(t.count - k, 4u);
    if (here < 4) {
      std::memcpy(rest, p, here * 16);
      p = rest;
    }
    const Boxes x = LoadBoxes(p);
    uint16x4_t touch = vdup_n_u16(0xFFFF), inside = touch, same = touch;
    for (uint32_t i = 0; i < 3; ++i) {
      touch = vand_u16(touch, vand_u16(vcge_s16(q.hi[i], x.lo[i]), vcge_s16(x.hi[i], q.lo[i])));
      inside = vand_u16(inside, vand_u16(vcge_s16(q.lo[i], x.lo[i]), vcge_s16(x.hi[i], q.hi[i])));
      same = vand_u16(same, vand_u16(vceq_s16(q.hi[i], x.lo[i]), vceq_s16(x.hi[i], q.lo[i])));
    }
    uint32_t go = LaneBits(vbic_u16(touch, same)) & ((1u << here) - 1);
    if (!go) continue;
    const uint32_t sure = LaneBits(inside);
    if (go & ~sure) go &= sure | LaneBits(Meet<Swept>(q, x));
    const uint64_t first = vget_lane_u64(vreinterpret_u64_u16(x.first), 0);
    const uint64_t last = vget_lane_u64(vreinterpret_u64_u16(x.tail), 0);
    for (; go; go &= go - 1) {
      const uint32_t i = uint32_t(std::countr_zero(go));
      const uint32_t from = uint32_t(first >> (16 * i)) & 0xFFFF, to = uint32_t(last >> (16 * i)) & 0xFFFF;
      Descend<Swept>(t, q, out, from, std::max(to, from + 1));
    }
  }
}

inline Tree OpenTree(uint8_t* base, uint32_t tree) {
  const uint8_t* const t = Host(base, tree);
  return {Host(base, Get(t)), Host(base, Get(t + 96)), Get16(t + 102)};
}

inline void SetCorners(Probe& q, int16x4_t lo, int16x4_t hi) {
  q.lo[0] = vdup_lane_s16(lo, 0);
  q.lo[1] = vdup_lane_s16(lo, 1);
  q.lo[2] = vdup_lane_s16(lo, 2);
  q.hi[0] = vdup_lane_s16(hi, 0);
  q.hi[1] = vdup_lane_s16(hi, 1);
  q.hi[2] = vdup_lane_s16(hi, 2);
}

template <bool Swept>
void Collect(uint8_t* base, const Tree& t, const Probe& q, uint32_t hits) {
  uint8_t* const h = Host(base, hits);
  const uint32_t list = Get(h), before = Get16(h + 6);
  Hits out{Host(base, list), Get16(h + 4), before};
  Query<Swept>(t, q, out);
  if (out.used == before) return;
  Put16(h + 6, out.used);
  banjo::hot::Card(base, list + 2 * before, 2 * (out.used - before));
  banjo::hot::Card(base, hits + 6, 2);
}

template <bool Swept>
bool QuerySegment(PPCContext& ctx, uint8_t* base) {
  const uint32_t segment = ctx.r4.u32, tree = ctx.r5.u32, hits = ctx.r6.u32;
  if (((segment | tree) & 15) || (Swept && (ctx.r3.u32 & 15))) return false;
  ctx.fpscr.enableFlushMode();
  const uint8_t* const t = Host(base, tree);
  const uint8_t* const s = Host(base, segment);
  const V a = LoadV(s), b = LoadV(s + 16), half = Splat(0.5f);
  const V origin = LoadV(t + 48), steps = LoadV(t + 64);
  const V part = vmulq_f32(b, half);
  const V middle = Fma(a, half, part), way = Fnms(a, half, part);
  V lo = vminq_f32(a, b), hi = vmaxq_f32(a, b);
  Probe q;
  if constexpr (Swept) {
    const V grow = LoadV(Host(base, ctx.r3.u32) + 64);
    lo = vsubq_f32(lo, grow);
    hi = vaddq_f32(hi, grow);
    q.grow = Splat3(grow);
  }
  q.scale = Splat3(vmulq_f32(LoadV(t + 80), half));
  q.shift = Splat3(vmulq_f32(origin, half));
  q.middle = Splat3(middle);
  q.half = Splat3(way);
  q.reach = Splat3(vabsq_f32(way));
  SetCorners(q, vqmovn_s32(vcvtq_s32_f32(vrndmq_f32(vmulq_f32(vsubq_f32(lo, origin), steps)))),
             vqmovn_s32(vcvtq_s32_f32(vrndpq_f32(vmulq_f32(vsubq_f32(hi, origin), steps)))));
  Collect<Swept>(base, OpenTree(base, tree), q, hits);
  return true;
}

template <bool Swept>
bool QueryPrepared(PPCContext& ctx, uint8_t* base) {
  if ((ctx.r3.u32 | ctx.r4.u32) & 15) return false;
  ctx.fpscr.enableFlushMode();
  const uint8_t* const p = Host(base, ctx.r4.u32);
  const uint8_t* const at = p + (Swept ? 16 : 0);
  Probe q;
  if constexpr (Swept) q.grow = Splat3(LoadV(p + 16));
  q.scale = Splat3(LoadV(at + 16));
  q.shift = Splat3(LoadV(at + 32));
  q.middle = Splat3(LoadV(at + 48));
  q.reach = Splat3(LoadV(at + 80));
  q.half = Splat3(LoadV(at + 96));
  const int16x8_t corners = vreinterpretq_s16_u8(vrev16q_u8(vld1q_u8(at + 112)));
  SetCorners(q, vget_low_s16(corners), vget_low_s16(vextq_s16(corners, corners, 3)));
  Collect<Swept>(base, OpenTree(base, ctx.r3.u32), q, Get(p));
  return true;
}

struct Frame {
  V axis[3];
  V origin;
  V across[3];
};

struct Box {
  V row[3];
  V across[3];
  V bulk[3];
  V size;
  V spread;
  V centre;
};

struct Leaf {
  V lo, hi;
  V centre, half;
};

struct Part {
  uint32_t guest;
  uint32_t stamp;
  V source[5];
  Box box;
};

constexpr uint32_t kParts = 32;
constexpr uint32_t kCompound = 10;
constexpr uint32_t kTreeShape = 8;
constexpr uint32_t kSweepFrame = 1872;

inline bool All3(Mask m) {
  return (~vget_lane_u64(vreinterpret_u64_u16(vmovn_u32(m)), 0) & 0x0000FFFFFFFFFFFFull) == 0;
}

inline V Blend3(const V* c, V v) {
  const V xy = vaddq_f32(vmulq_laneq_f32(c[0], v, 0), vmulq_laneq_f32(c[1], v, 1));
  return vaddq_f32(xy, vmulq_laneq_f32(c[2], v, 2));
}

inline V Exact3(const V* c, V v) {
  const V yx = vaddq_f32(vmulq_laneq_f32(c[1], v, 1), vmulq_laneq_f32(c[0], v, 0));
  return vaddq_f32(vaddq_f32(Splat(0.0f), vmulq_laneq_f32(c[2], v, 2)), yx);
}

inline V Echo(V v) { return vcopyq_laneq_f32(v, 3, v, 1); }

inline void Flip(const V* r, V* c) {
  const V4 t = Transpose(r[0], r[1], r[2], r[2]);
  c[0] = t.x;
  c[1] = t.y;
  c[2] = t.z;
}

inline Frame LoadFrame(const uint8_t* p) {
  Frame f;
  for (uint32_t i = 0; i < 3; ++i) f.axis[i] = LoadV(p + 16 * i);
  f.origin = LoadV(p + 48);
  Flip(f.axis, f.across);
  return f;
}

inline Mask Differ(V a, V b) { return veorq_u32(Bits(a), Bits(b)); }
inline bool Zero(Mask m) { return vmaxvq_u32(m) == 0; }

struct Sweep {
  PPCContext& ctx;
  uint8_t* base;
  uint32_t shape, body, target, sp;
  const uint8_t* tree;
  V parallel, padding;
  Frame frame;
  V scale, shift;
  uint32_t stamp;
  std::array<uint32_t, kParts> known;
  std::array<Part, kParts> parts;

  Sweep(PPCContext& c, uint8_t* b, uint32_t shape_, uint32_t body_, uint32_t target_)
      : ctx(c), base(b), shape(shape_), body(body_), target(target_), sp(c.r1.u32 - kSweepFrame), stamp(0) {
    known.fill(0);
  }

  uint8_t* At(uint32_t a) const { return Host(base, a); }

  void Shape(Box& b, V half, V centre) const {
    V grown[3];
    for (uint32_t i = 0; i < 3; ++i) grown[i] = vaddq_f32(vabsq_f32(b.row[i]), parallel);
    Flip(b.row, b.across);
    Flip(grown, b.bulk);
    b.size = vaddq_f32(half, padding);
    b.spread = Blend3(grown, b.size);
    b.centre = centre;
  }

  void Place(Box& b, V x, V y, V z, V half, V centre) const {
    b.row[0] = Echo(Exact3(frame.across, x));
    b.row[1] = Echo(Exact3(frame.across, y));
    b.row[2] = Echo(Exact3(frame.across, z));
    Shape(b, half, Echo(Exact3(frame.across, vsubq_f32(centre, frame.origin))));
  }

  static bool Touch(const Box& b, const Leaf& n) {
    const V d = Blend3(b.across, vsubq_f32(b.centre, n.centre));
    const Mask own = vcgtq_f32(vaddq_f32(Blend3(b.bulk, n.half), b.size), vabsq_f32(d));
    const Mask other = vcgtq_f32(vaddq_f32(b.spread, n.half), vabsq_f32(Blend3(b.row, d)));
    return All3(vandq_u32(own, other));
  }

  Leaf Open(const uint8_t* node) const {
    const V half = Splat(0.5f);
    const int16x8_t w = vreinterpretq_s16_u8(vrev16q_u8(vld1q_u8(node)));
    Leaf n;
    n.lo = Fma(vcvtq_f32_s32(vmovl_s16(vget_low_s16(w))), scale, shift);
    n.hi = Fma(vcvtq_f32_s32(vmovl_s16(vget_low_s16(vextq_s16(w, w, 3)))), scale, shift);
    n.half = vmulq_f32(half, vsubq_f32(n.hi, n.lo));
    n.centre = vmulq_f32(half, vaddq_f32(n.lo, n.hi));
    return n;
  }

  static uint32_t Sibling(const uint8_t* node) { return node[14] ? 16 : Get16(node + 12) * 16; }

  void Measure() {
    shift = LoadV(tree + 48);
    scale = LoadV(tree + 80);
  }

  bool Meet(uint32_t place, uint32_t box, uint32_t node) {
    ctx.r3.u64 = shape;
    ctx.r4.u64 = place;
    ctx.r5.u64 = box;
    ctx.r6.u64 = target;
    ctx.r7.u64 = node;
    MeetLeaf(ctx, base);
    ++stamp;
    Measure();
    return ctx.r3.u8 != 0;
  }

  void Reload(Box& b, uint32_t place, uint32_t box) const {
    const uint8_t* const p = At(place);
    for (uint32_t i = 0; i < 3; ++i) b.row[i] = LoadV(p + 16 * i);
    Shape(b, LoadV(At(box) + 144), LoadV(p + 64));
  }

  bool Below(uint32_t place, uint32_t box, uint32_t first, uint32_t second) {
    std::array<uint32_t, 512> open;
    uint32_t n = 2;
    open[0] = second;
    open[1] = first;
    Box b;
    Reload(b, place, box);
    do {
      const uint32_t at = open[--n];
      const uint8_t* const node = At(at);
      const Leaf leaf = Open(node);
      if (!Touch(b, leaf)) continue;
      if (node[14]) {
        StoreV(At(place + 48), vsubq_f32(b.centre, leaf.centre));
        if (!Meet(place, box, at)) return false;
        Reload(b, place, box);
        continue;
      }
      open[n] = at + 16 + Sibling(node + 16);
      __builtin_prefetch(At(open[n]));
      open[n + 1] = at + 16;
      n += 2;
    } while (n);
    return true;
  }

  const Part& Find(uint32_t name, uint32_t bound) {
    uint32_t guest = Get(At(shape + 4 * (name + 5637)));
    if (!guest) {
      ctx.r3.u64 = shape;
      ctx.r4.u64 = body;
      ctx.r5.u64 = name;
      ctx.r6.u64 = bound;
      PlacePart(ctx, base);
      ++stamp;
      guest = ctx.r3.u32;
    }
    Part& p = parts[name % kParts];
    uint32_t& tag = known[name % kParts];
    if (tag == name + 1 && p.guest == guest && p.stamp == stamp) return p;
    const uint8_t* const t = At(target);
    Mask moved = Differ(LoadV(t + 48), frame.origin);
    for (uint32_t i = 0; i < 3; ++i) moved = vorrq_u32(moved, Differ(LoadV(t + 16 * i), frame.axis[i]));
    if (!Zero(moved)) {
      frame = LoadFrame(t);
      known.fill(0);
    }
    const uint8_t* const s = At(guest);
    const V now[5] = {LoadV(s), LoadV(s + 16), LoadV(s + 32), LoadV(s + 144), LoadV(s + 160)};
    if (tag == name + 1) {
      Mask other = Differ(now[0], p.source[0]);
      for (uint32_t i = 1; i < 5; ++i) other = vorrq_u32(other, Differ(now[i], p.source[i]));
      if (Zero(other)) {
        p.guest = guest;
        p.stamp = stamp;
        return p;
      }
    }
    std::memcpy(p.source, now, sizeof(now));
    Place(p.box, now[0], now[1], now[2], now[3], now[4]);
    p.guest = guest;
    p.stamp = stamp;
    tag = name + 1;
    return p;
  }

  bool ListOnce() {
    if (int32_t(Get(At(body + 192)))) return true;
    ctx.r3.u64 = shape;
    ctx.r4.u64 = body;
    ctx.r5.u64 = Get(At(target + 176));
    ctx.r6.u64 = Get(At(target + 180));
    ListParts(ctx, base);
    ++stamp;
    if (!Get(At(body + 192))) return false;
    const uint32_t count = Get16(At(Get(At(body + 128)) + 122));
    Put(At(shape + 23572), count);
    banjo::hot::Card(base, shape + 23572, 4);
    ctx.r3.u64 = shape + 22548;
    ctx.r4.u64 = 0;
    ctx.r5.u64 = count * 4;
    FillBytes(ctx, base);
    return true;
  }

  bool Parts(const Leaf& leaf, uint32_t place, uint32_t flag, uint32_t node, uint32_t second) {
    if (!ListOnce()) return false;
    const uint32_t bound = Get(At(body + 128));
    for (int32_t i = 0; i < int32_t(Get(At(body + 192))); ++i) {
      const uint32_t name = *At(Get(At(body + 188)) + uint32_t(i));
      const Part& p = Find(name, bound);
      if (At(Get(At(p.guest + 128)))[8] == kTreeShape || !Touch(p.box, leaf)) continue;
      uint8_t* const s = At(place);
      for (uint32_t k = 0; k < 3; ++k) StoreV(s + 16 * k, p.box.row[k]);
      StoreV(s + 48, vsubq_f32(p.box.centre, leaf.centre));
      StoreV(s + 64, p.box.centre);
      Put(s + 112, flag);
      Put(s + 116, 0u - flag);
      if (!(second ? Below(place, p.guest, node, second) : Meet(place, p.guest, node))) return false;
    }
    return true;
  }
};

bool SweepBox(PPCContext& ctx, uint8_t* base) {
  const uint32_t shape = ctx.r3.u32, body = ctx.r4.u32, target = ctx.r5.u32, flag = ctx.r6.u32;
  if ((ctx.r1.u32 | body | target) & 15) return false;
  ctx.fpscr.enableFlushMode();
  const uint64_t sp = ctx.r1.u64;
  Sweep s(ctx, base, shape, body, target);
  const uint32_t whole = s.sp + 96;
  const uint8_t* const a = s.At(body);
  const uint8_t* const tree = s.At(Get(s.At(Get(s.At(target + 128)) + 208)));
  s.parallel = LoadV(s.At(kParallel));
  s.padding = SplatBits(Get(s.At(kPadding)));
  s.frame = LoadFrame(s.At(target));
  s.tree = tree;
  s.Measure();
  Put(s.At(shape + 24020), 0);
  Put(s.At(shape + 24028), target);
  banjo::hot::Card(base, shape + 24020, 12);
  ctx.r1.u64 = sp - kSweepFrame;

  const V half = LoadV(a + 144);
  Box box;
  s.Place(box, LoadV(a), LoadV(a + 16), LoadV(a + 32), half, LoadV(a + 160));
  const V reach = Fma(vabsq_f32(box.row[2]), vdupq_laneq_f32(half, 2),
                      Fma(vabsq_f32(box.row[0]), vdupq_laneq_f32(half, 0),
                          vmulq_f32(vabsq_f32(box.row[1]), vdupq_laneq_f32(half, 1))));
  V least = vsubq_f32(box.centre, reach), most = vaddq_f32(box.centre, reach);
  uint8_t* const w = s.At(whole);
  for (uint32_t i = 0; i < 3; ++i) StoreV(w + 16 * i, box.row[i]);
  StoreV(w + 64, box.centre);
  StoreV(w + 80, least);
  StoreV(w + 96, most);
  Put(w + 112, flag);
  Put(w + 116, 0u - flag);
  const V extent = Dot3(half, half);

  std::array<uint32_t, 512> open;
  uint32_t n = 1;
  open[0] = Get(tree);
  bool more = true;
  while (n && more) {
    const uint32_t at = open[--n];
    const uint8_t* const node = s.At(at);
    const Leaf leaf = s.Open(node);
    if (!All3(vandq_u32(vcgeq_f32(leaf.hi, least), vcgeq_f32(most, leaf.lo)))) continue;
    const bool last = node[14] != 0;
    const uint32_t first = at + 16, second = last ? 0 : first + Sweep::Sibling(node + 16);
    if (!last && !All3(vcgtq_f32(extent, Dot3(leaf.half, leaf.half)))) {
      __builtin_prefetch(s.At(second));
      open[n] = second;
      open[n + 1] = first;
      n += 2;
      continue;
    }
    if (!Sweep::Touch(box, leaf)) continue;
    if (s.At(Get(a + 128))[8] == kCompound) {
      more = s.Parts(leaf, s.sp + (last ? 224 : 352), flag, last ? at : first, second);
    } else {
      StoreV(w + 48, vsubq_f32(box.centre, leaf.centre));
      more = last ? s.Meet(whole, body, at) : s.Below(whole, body, first, second);
      least = LoadV(w + 80);
      most = LoadV(w + 96);
    }
    s.Reload(box, whole, body);
  }
  ctx.r1.u64 = sp;
  ctx.r3.u64 = more;
  return true;
}

struct Push {
  V turn, move;
};

inline Push LoadPush(const uint8_t* p) { return {LoadV(p), LoadV(p + 16)}; }

inline void StorePush(uint8_t* p, const Push& v) {
  StoreV(p, v.turn);
  StoreV(p + 16, v.move);
}

inline Push Sum(const Push& a, const Push& b) { return {vaddq_f32(a.turn, b.turn), vaddq_f32(a.move, b.move)}; }

inline Mask Numbers(const Push& p) { return vandq_u32(vceqq_f32(p.turn, p.turn), vceqq_f32(p.move, p.move)); }

inline V Word(const uint8_t* p) { return SplatBits(Get(p)); }

struct Chain {
  uint8_t* base;
  const uint8_t* body;
  const uint8_t* parents;

  uint32_t Slot(uint32_t array, int32_t link) const { return Get(body + array) + uint32_t(link) * 32; }
  uint32_t Joint(int32_t link) const { return Get(body + (link + 24) * 4); }
};

template <uint32_t Table>
inline Push Through(const uint8_t* joint, uint8_t kind, Push p) {
  if (kind == 1) {
    const V arm = LoadV(joint + 640), arm1 = Yzxw(arm), arm2 = Zxyw(arm);
    p.move = Nmsub(arm1, Zxyw(p.turn), Fma(Yzxw(p.turn), arm2, p.move));
    const uint8_t* const own = joint + (Table == 0 ? 544 : 592);
    const uint8_t* const other = joint + (Table == 0 ? 448 : 496);
    const V turned = Rows3(p.turn, LoadV(own), LoadV(own + 16), LoadV(own + 32));
    const V moved = Rows3(p.move, LoadV(other), LoadV(other + 16), LoadV(other + 32));
    p.turn = vsubq_f32(p.turn, vaddq_f32(moved, turned));
    p.move = Nmsub(Yzxw(p.turn), arm2, Fma(arm1, Zxyw(p.turn), p.move));
    return p;
  }
  const uint8_t* const table = joint + (Table == 0 ? 448 : 416);
  const V along = vaddq_f32(Dot3(LoadV(table), p.move), Dot3(LoadV(table + 16), p.turn));
  const V loss = vsubq_f32(Splat(0.0f), vmulq_f32(along, Word(joint + (Table == 0 ? 484 : 480))));
  if (kind == 0) p.turn = Fma(LoadV(joint + 384), loss, p.turn);
  p.move = Fma(LoadV(joint + 400), loss, p.move);
  return p;
}

inline uint8_t KindOf(uint8_t* base, const uint8_t* joint) { return Host(base, Get(joint + 16))[13]; }

struct Route {
  int32_t from, to;
  uint64_t name;

  bool Clamp(const Chain& c) {
    const int32_t last = int32_t(c.parents[116]) - 1;
    if (from > last || to > last) {
      from = std::min(from, last);
      if (to > last) {
        to = last;
        name = uint64_t(int64_t(last));
      }
    }
    return to != -1;
  }
};

template <class Up>
bool Climb(const Chain& c, Route& r, std::array<int32_t, 128>& path, uint32_t& n, Up up) {
  n = 0;
  while (r.to != r.from) {
    if (r.to > r.from) {
      const uint32_t parent = Get(c.parents + (r.to + 1) * 4);
      if (!up(r.to, int32_t(parent))) return false;
      r.to = int32_t(parent);
      r.name = parent;
    } else {
      path[n++] = r.from;
      r.from = int32_t(Get(c.parents + (r.from + 1) * 4));
    }
  }
  return true;
}

bool PropagateThrough(PPCContext& ctx, uint8_t* base) {
  const uint8_t* const body = Host(base, ctx.r3.u32);
  const Chain c{base, body, Host(base, Get(body))};
  Route r{ctx.r4.s32, ctx.r5.s32, ctx.r5.u64};
  if (!r.Clamp(c)) {
    ctx.r3.u64 = ~uint64_t(0);
    return true;
  }
  ctx.fpscr.enableFlushMode();
  const int32_t start = r.from;
  std::array<int32_t, 128> path;
  uint32_t n;
  const bool climbed = Climb(c, r, path, n, [&](int32_t link, int32_t parent) {
    const uint32_t own = c.Slot(196, link), at = c.Joint(link);
    uint8_t* const joint = Host(base, at);
    const Push p = Through<0>(joint, KindOf(base, joint), LoadPush(Host(base, own)));
    const uint32_t places[3] = {at + 32, c.Slot(188, parent), c.Slot(196, parent)};
    Push sums[3];
    Mask numbers = vdupq_n_u32(~0u);
    for (uint32_t i = 0; i < 3; ++i) {
      sums[i] = Sum(LoadPush(Host(base, places[i])), p);
      numbers = vandq_u32(numbers, Numbers(sums[i]));
    }
    if (!vminvq_u32(numbers)) [[unlikely]] return false;
    for (uint32_t i = 0; i < 3; ++i) {
      StorePush(Host(base, places[i]), sums[i]);
      banjo::hot::Card(base, places[i], 32);
    }
    StorePush(Host(base, own), {Splat(0.0f), Splat(0.0f)});
    banjo::hot::Card(base, own, 32);
    return true;
  });
  ctx.r4.s64 = start;
  ctx.r5.u64 = r.name;
  if (!climbed) return false;
  if (n) {
    const uint32_t totals = Get(body + 188);
    std::array<Push, 128> sums;
    Push sum = LoadPush(Host(base, totals + uint32_t(r.to) * 32));
    const Push first = sum;
    Mask numbers = vdupq_n_u32(~0u);
    for (uint32_t i = n; i-- > 0;) {
      const uint8_t* const joint = Host(base, c.Joint(path[i]));
      const Push seen = LoadPush(joint + 32);
      const Push p = Through<1>(joint, KindOf(base, joint),
                                {vsubq_f32(sum.turn, seen.turn), vsubq_f32(sum.move, seen.move)});
      sum = Sum(LoadPush(Host(base, totals + uint32_t(path[i]) * 32)), p);
      sums[i] = sum;
      numbers = vandq_u32(numbers, Numbers(sum));
    }
    if (!vminvq_u32(numbers)) [[unlikely]] return false;
    for (uint32_t i = n; i-- > 0;) {
      const uint32_t at = c.Joint(path[i]) + 32, own = totals + uint32_t(path[i]) * 32;
      StorePush(Host(base, at), i + 1 == n ? first : sums[i + 1]);
      banjo::hot::Card(base, at, 32);
      StorePush(Host(base, own), sums[i]);
      banjo::hot::Card(base, own, 32);
    }
  }
  ctx.r3.u64 = r.name;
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
  original(ctx, base);
  Judge(t, mine.r3.u64 == ctx.r3.u64 && std::memcmp(after, it, kCursor) == 0, ctx, mine.r3.u64, "cursor");
  return true;
}

[[gnu::noinline]] bool CheckHits(Tally& t, PPCContext& ctx, uint8_t* base, Native native, PPCFunc* original,
                                 uint32_t hits) {
  uint8_t* const h = Host(base, hits);
  const uint32_t before = Get16(h + 6);
  uint8_t* const list = Host(base, Get(h));
  PPCContext mine = ctx;
  if (!native(mine, base)) return false;
  ctx.fpscr.csr = mine.fpscr.csr;
  const uint32_t used = Get16(h + 6);
  const std::vector<uint8_t> found(list + 2 * before, list + 2 * used);
  Put16(h + 6, before);
  original(ctx, base);
  const bool same = Get16(h + 6) == used && std::memcmp(found.data(), list + 2 * before, found.size()) == 0;
  Judge(t, same, ctx, used, "hits");
  return true;
}

[[gnu::noinline]] bool CheckImpulse(Tally& t, PPCContext& ctx, uint8_t* base) {
  const uint8_t* const body = Host(base, ctx.r3.u32);
  const Chain c{base, body, Host(base, Get(body))};
  Route r{ctx.r4.s32, ctx.r5.s32, ctx.r5.u64};
  std::vector<uint8_t*> touched;
  if (r.Clamp(c)) {
    std::array<int32_t, 128> path;
    uint32_t n;
    Climb(c, r, path, n, [&](int32_t link, int32_t parent) {
      for (const uint32_t a : {c.Joint(link) + 32, c.Slot(188, parent), c.Slot(196, parent), c.Slot(196, link)})
        touched.push_back(Host(base, a));
      return true;
    });
    while (n) {
      const int32_t link = path[--n];
      for (const uint32_t a : {c.Joint(link) + 32, c.Slot(188, link)}) touched.push_back(Host(base, a));
    }
  }
  const auto save = [&] {
    std::vector<uint8_t> v;
    for (const uint8_t* p : touched) v.insert(v.end(), p, p + 32);
    return v;
  };
  const std::vector<uint8_t> before = save();
  PPCContext mine = ctx;
  const bool ran = PropagateThrough(mine, base);
  ctx.fpscr.csr = mine.fpscr.csr;
  const std::vector<uint8_t> after = save();
  for (size_t i = 0; i < touched.size(); ++i) std::memcpy(touched[i], before.data() + 32 * i, 32);
  if (!ran) return false;
  kPropagateImpulse(ctx, base);
  Judge(t, mine.r3.u64 == ctx.r3.u64 && save() == after, ctx, mine.r3.u64, "impulses");
  return true;
}

#if !defined(__SWITCH__)
struct Meeting {
  std::array<uint32_t, 5> args;
  std::array<uint8_t, 88> place;
};

struct Script {
  std::vector<Meeting> planned;
  size_t next = 0;
  bool same = true;
};

thread_local Script* t_plan = nullptr;
thread_local Script* t_watch = nullptr;

Meeting Describe(const PPCContext& ctx, uint8_t* base) {
  Meeting m{{ctx.r3.u32, 0, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32}, {}};
  const uint8_t* const p = Host(base, ctx.r4.u32);
  std::memcpy(m.place.data(), p, 80);
  std::memset(m.place.data() + 48, 0, 16);
  std::memcpy(m.place.data() + 80, p + 112, 8);
  return m;
}

bool Same(const Meeting& a, const Meeting& b) { return a.args == b.args && a.place == b.place; }

[[gnu::noinline]] bool CheckBox(Tally& t, PPCContext& ctx, uint8_t* base) {
  Script script;
  PPCContext mine = ctx;
  t_plan = &script;
  const bool ran = SweepBox(mine, base);
  t_plan = nullptr;
  if (!ran) return false;
  ctx.fpscr.csr = mine.fpscr.csr;
  t_watch = &script;
  kBoxAgainstTree(ctx, base);
  t_watch = nullptr;
  const bool whole = ctx.r3.u32 == 0 ? script.next <= script.planned.size() : script.next == script.planned.size();
  Judge(t, script.same && whole, ctx, script.planned.size() << 32 | script.next, "meetings planned and made");
  return true;
}
#endif

}  // namespace

bool OctreeNext(PPCContext& ctx, uint8_t* base) {
  static Tally tally{"octree next"};
  if (!On(REXCVAR_GET(gtav_nr_physics_octree))) return false;
  if (Due()) [[unlikely]] return CheckCursor(tally, ctx, base, Iterate<false>, kOctreeNext);
  return Iterate<false>(ctx, base);
}

bool OctreeFirst(PPCContext& ctx, uint8_t* base) {
  static Tally tally{"octree first"};
  if (!On(REXCVAR_GET(gtav_nr_physics_octree))) return false;
  if (Due()) [[unlikely]] return CheckCursor(tally, ctx, base, Iterate<true>, kOctreeFirst);
  return Iterate<true>(ctx, base);
}

bool TreeSegment(PPCContext& ctx, uint8_t* base) {
  static Tally tally{"tree segment"};
  if (!On(REXCVAR_GET(gtav_nr_physics_bvh))) return false;
  if (Due()) [[unlikely]] return CheckHits(tally, ctx, base, QuerySegment<false>, kTreeSegment, ctx.r6.u32);
  return QuerySegment<false>(ctx, base);
}

bool TreeSweptSphere(PPCContext& ctx, uint8_t* base) {
  static Tally tally{"tree swept sphere"};
  if (!On(REXCVAR_GET(gtav_nr_physics_bvh))) return false;
  if (Due()) [[unlikely]] return CheckHits(tally, ctx, base, QuerySegment<true>, kTreeSweptSphere, ctx.r6.u32);
  return QuerySegment<true>(ctx, base);
}

bool TreePreparedSegment(PPCContext& ctx, uint8_t* base) {
  static Tally tally{"tree prepared segment"};
  if (!On(REXCVAR_GET(gtav_nr_physics_bvh))) return false;
  if (Due()) [[unlikely]]
    return CheckHits(tally, ctx, base, QueryPrepared<false>, kTreePreparedSegment, Get(Host(base, ctx.r4.u32)));
  return QueryPrepared<false>(ctx, base);
}

bool TreePreparedSweptSphere(PPCContext& ctx, uint8_t* base) {
  static Tally tally{"tree prepared swept sphere"};
  if (!On(REXCVAR_GET(gtav_nr_physics_bvh))) return false;
  if (Due()) [[unlikely]]
    return CheckHits(tally, ctx, base, QueryPrepared<true>, kTreePreparedSweptSphere, Get(Host(base, ctx.r4.u32)));
  return QueryPrepared<true>(ctx, base);
}

bool BoxAgainstTree(PPCContext& ctx, uint8_t* base) {
  if (!On(REXCVAR_GET(gtav_nr_physics_box))) return false;
#if !defined(__SWITCH__)
  static Tally tally{"box against tree"};
  if (Due()) [[unlikely]] return CheckBox(tally, ctx, base);
#endif
  return SweepBox(ctx, base);
}

bool SeeLeaf([[maybe_unused]] PPCContext& ctx, [[maybe_unused]] uint8_t* base) {
#if !defined(__SWITCH__)
  if (t_plan) [[unlikely]] {
    t_plan->planned.push_back(Describe(ctx, base));
    ctx.r3.u64 = 1;
    return true;
  }
  if (t_watch) [[unlikely]] {
    Script& s = *t_watch;
    s.same = s.same && s.next < s.planned.size() && Same(s.planned[s.next], Describe(ctx, base));
    ++s.next;
  }
#endif
  return false;
}

bool PropagateImpulse(PPCContext& ctx, uint8_t* base) {
  static Tally tally{"impulse"};
  if (!On(REXCVAR_GET(gtav_nr_physics_impulse))) return false;
  if (Due()) [[unlikely]] return CheckImpulse(tally, ctx, base);
  return PropagateThrough(ctx, base);
}

bool BoxAgainstBox(PPCContext&, uint8_t*) { return false; }

}  // namespace gtav::physics
#else
namespace gtav::physics {

bool OctreeNext(PPCContext&, uint8_t*) { return false; }
bool OctreeFirst(PPCContext&, uint8_t*) { return false; }
bool TreeSegment(PPCContext&, uint8_t*) { return false; }
bool TreeSweptSphere(PPCContext&, uint8_t*) { return false; }
bool TreePreparedSegment(PPCContext&, uint8_t*) { return false; }
bool TreePreparedSweptSphere(PPCContext&, uint8_t*) { return false; }
bool BoxAgainstTree(PPCContext&, uint8_t*) { return false; }
bool SeeLeaf(PPCContext&, uint8_t*) { return false; }
bool PropagateImpulse(PPCContext&, uint8_t*) { return false; }
bool BoxAgainstBox(PPCContext&, uint8_t*) { return false; }

}  // namespace gtav::physics
#endif
