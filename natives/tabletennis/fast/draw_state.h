// tabletennis-nx (2026-12-27): what the natives of the draw submission share (n_82159148.h, n_8215A1F0.h, n_8215B490.h, n_820F0C20.h,
// n_820F1CD0.h, n_82226048.h, n_8225E560.h): setting a Direct3D state by its number, as the game's effects do; an effect's begin and
// end; a material's begin and end, its passes, a geometry's draw; a model's geometries that belong in a bucket.
//
// The game keeps a state as (offset, value). The device holds a table of its setters, a guest function a word: render states from
// +96 on (offset 40 ZEnable ... 384 PresentImmediateThreshold), sampler states from +484 on (offset 0 AddressU ... 76
// PointBorderEnable). The game reads the word and jumps to it, which here means: every register handed over through memory, a search
// for the host function of that guest address, a jump. All of these setters are the renderer's hooks, so this table has them by
// offset, each with the guest address it stands for: the device's word is read and compared (as it lies in memory, no byte
// turned) and the hook is called. Any other word: called by its address, as the game does.
#pragma once
#include <bit>

// D3DDevice_SetRenderState_*, offsets 40 to 384 in steps of 4.
#define TT_RENDER_SETTERS(X)                                                                                                \
  X(82355600) X(82355688) X(82355650) X(82354F48) X(82354F10) X(82354FC8) X(82355398) X(823554E0) X(82355100) X(82355198)    \
  X(82355068) X(823552A8) X(82355320) X(82355230) X(82354F80) X(82355438) X(823554A8) X(823556D0) X(82355720) X(823557A0)    \
  X(823557E8) X(82355830) X(82355768) X(82355968) X(82355990) X(823559B8) X(823558A0) X(823558E8) X(82355930) X(82355868)    \
  X(823559E0) X(82355A08) X(82355A30) X(82355A58) X(82355DB0) X(82355E08) X(82355DA0) X(82355E58) X(82355C18) X(82355C50)    \
  X(82355A98) X(82355AB0) X(82355B70) X(82355C80) X(82355CC8) X(82355D10) X(82355D58) X(82356238) X(823565F8) X(82356598)    \
  X(823565C8) X(82355EA8) X(82355ED8) X(82355F08) X(82355F38) X(82355F68) X(82355F98) X(82355FC8) X(82355FF8) X(82356020)    \
  X(82356050) X(82356080) X(823560B0) X(823560E0) X(82356110) X(82356140) X(82356170) X(82356258) X(823562B8) X(82356370)    \
  X(82356428) X(823564E0) X(82356628) X(82356660) X(82356698) X(823566C0) X(823566F8) X(82356738) X(82356768) X(82356798)    \
  X(823567C8) X(823567F8) X(82356830) X(82356868) X(823568A0) X(823568C8) X(823568D8)
// D3DDevice_SetSamplerState_*, offsets 0 to 76 in steps of 4.
#define TT_SAMPLER_SETTERS(X)                                                                                               \
  X(82357038) X(82357088) X(823570D8) X(82356FC8) X(82356A88) X(823568F8) X(82356C18) X(82356E28) X(82356EC8) X(82356D08)    \
  X(82356B80) X(823569F0) X(82356C70) X(82356F48) X(82357128) X(82356D80) X(82357180) X(823571D8) X(82357230) X(82357288)

#define TT_SETTER(ID) REX_EXTERN(sub_##ID);
TT_RENDER_SETTERS(TT_SETTER)
TT_SAMPLER_SETTERS(TT_SETTER)
#undef TT_SETTER

REX_EXTERN(sub_820EE710);
REX_EXTERN(sub_82159148);
REX_EXTERN(sub_82154218);
REX_EXTERN(sub_8215A370);
REX_EXTERN(sub_8215B638);
REX_EXTERN(sub_823588E0);
REX_EXTERN(sub_824340A0);

namespace tt::native::draw {

TT_INLINE uint64_t ld64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return __builtin_bswap64(v);
}
// A word as it lies in memory: for comparisons.
TT_INLINE uint32_t ldword(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}

// Whether any bit of v is set.
TT_INLINE bool any_bit(f4 v) {
#if defined(__aarch64__)
  const uint64x2_t w = vreinterpretq_u64_f32(simde__m128_to_neon_f32(v));
  return (vgetq_lane_u64(w, 0) | vgetq_lane_u64(w, 1)) != 0;
#else
  return simde_mm_movemask_epi8(simde_mm_cmpeq_epi8(simde_mm_castps_si128(v), simde_mm_setzero_si128())) != 0xFFFF;
#endif
}

// The store card of the page at ea. (On the PC card() leaves out the pages the renderer never reads, which the generated code marks
// and the bench asks for.)
TT_INLINE void mark_page(uint8_t* base, uint32_t ea) {
#if defined(__aarch64__)
  ::banjo::hot::CardPage(base, ea >> 12);
#else
  rex::memory::MarkStoreCardsAt(base, ea, 1);
#endif
}

struct Setter {
  PPCFunc* hook;
  uint32_t word;  // the guest address as it lies in memory
};
#define TT_SETTER(ID) {&sub_##ID, __builtin_bswap32(0x##ID##u)},
#define TT_NONE {nullptr, 0xFFFFFFFFu}
constexpr uint32_t kRenderSetters = 97, kSamplerSetters = 20;
inline const Setter kRender[kRenderSetters] = {TT_NONE, TT_NONE, TT_NONE, TT_NONE, TT_NONE, TT_NONE, TT_NONE, TT_NONE, TT_NONE, TT_NONE,
                                               TT_RENDER_SETTERS(TT_SETTER)};
inline const Setter kSampler[kSamplerSetters] = {TT_SAMPLER_SETTERS(TT_SETTER)};
#undef TT_NONE
#undef TT_SETTER

[[gnu::noinline, gnu::cold]] inline void CallGuest(PPCContext& ctx, uint8_t* base, uint32_t target) { REX_CALL_INDIRECT_FUNC(target); }

// The setter at `offset` of the table that starts at `setters` in the device, for the arguments in ctx.
template <uint32_t N>
TT_INLINE void Call(PPCContext& ctx, uint8_t* base, const Setter (&known)[N], const uint8_t* setters, uint32_t offset) {
  const uint32_t word = ldword(setters + offset), k = std::rotr(offset, 2);  // an odd offset: a huge k
  if (k < N && known[k].word == word) [[likely]]
    known[k].hook(ctx, base);
  else
    CallGuest(ctx, base, __builtin_bswap32(word));
}
// (device, value)
TT_INLINE void SetRender(PPCContext& ctx, uint8_t* base, uint32_t device, const uint8_t* d, uint32_t offset, uint32_t value) {
  ctx.r3.u64 = device, ctx.r4.u64 = value;
  Call(ctx, base, kRender, d + 96, offset);
}
// (device, sampler, value)
TT_INLINE void SetSampler(PPCContext& ctx, uint8_t* base, uint32_t device, const uint8_t* d, uint32_t sampler, uint32_t offset,
                          uint32_t value) {
  ctx.r3.u64 = device, ctx.r4.u64 = sampler, ctx.r5.u64 = value;
  Call(ctx, base, kSampler, d + 484, offset);
}

// ---- an effect's state (the fields: n_82159148.h) ----------------------------------------------------------------------------------
// The end of an effect (sub_8215A1F0): each state its passes have set goes back to the game's default, and it has no technique.
//
//   +692 bit 0: for each bit of the 128 at +320, from the first word's highest on, the render state of that number
//   +692 bit 1: for each bit of the 8 x 128 at +384, the sampler state (bits 0-4 of the number) of the sampler (the rest)
//   the defaults: 0x825C1FB0, (offset, value) for each render state; 0x825C2268, (-, offset, value) for each sampler state.
//
// A set bit is taken off with its number (clz), so the work is per state. The samplers' 128 bytes, nearly always empty, are looked at
// once, all together, before any is taken word by word.
constexpr uint32_t kRenderDefaults = 0x825C1FB0u, kSamplerDefaults = 0x825C2268u;

template <class Each>
TT_INLINE void EachBit(uint64_t bits, Each&& each) {
  while (bits != 0) {
    const uint32_t b = uint32_t(__builtin_clzll(bits));
    bits &= ~(uint64_t(1) << 63 >> b);
    each(b);
  }
}
TT_INLINE bool AnyOf128(const uint8_t* p) {
  const auto four = [](const uint8_t* q) { return bor(bor(ldraw(q), ldraw(q + 16)), bor(ldraw(q + 32), ldraw(q + 48))); };
  return any_bit(bor(four(p), four(p + 64)));
}

[[gnu::noinline]] inline void SamplerDefaults(PPCContext& ctx, uint8_t* base, const uint8_t* s, uint32_t device, const uint8_t* d) {
  const uint8_t* const table = at(base, kSamplerDefaults);
  const uint8_t* word = s + 384;
  for (uint32_t sampler = 0; sampler < 32; sampler += 2, word += 8)
    EachBit(ld64(word), [&](uint32_t b) {
      const uint64_t one = ld64(table + 8 * (b & 31));
      SetSampler(ctx, base, device, d, sampler + (b >> 5), uint32_t(one >> 32) & 0xFFFFu, uint32_t(one));
    });
}

TT_INLINE void EndEffect(PPCContext& ctx, uint8_t* base, uint32_t state) {
  uint8_t* const s = at(base, state);
  const uint32_t keep = ld32(s + 692);
  if ((keep & 3u) != 0) {
    const uint32_t device = ld32(s + 700);
    const uint8_t* const d = at(base, device);
    if ((keep & 1u) != 0) [[likely]] {
      const auto word = [&](const uint8_t* bits, const uint8_t* defaults) {
        EachBit(ld64(bits), [&](uint32_t b) {
          const uint64_t one = ld64(defaults + 8 * b);
          SetRender(ctx, base, device, d, uint32_t(one >> 32), uint32_t(one));
        });
      };
      word(s + 320, at(base, kRenderDefaults));
      word(s + 328, at(base, kRenderDefaults + 512));
    }
    if ((ld32(s + 692) & 2u) != 0 && AnyOf128(s + 384)) [[unlikely]] SamplerDefaults(ctx, base, s, device, d);
  }
  std::memset(s + 516, 0, 8);
  mark_page(base, state + 516);
}

// The start of an effect (sub_8215B490) on the state the reference at `ref` holds: `technique` becomes its technique (bits 18-31, the
// place in the table at +512), and what its passes set is collected for EndEffect (keep). Returns the technique's number of passes.
// An effect that was left open (0x825FC024, none in the calls recorded) is ended first.
constexpr uint32_t kCurrentState = 0x825FC02Cu, kOpenState = 0x825FC024u;
[[gnu::noinline, gnu::cold]] inline void EndOpenEffect(PPCContext& ctx, uint8_t* base, uint32_t open) {
  uint8_t* const o = at(base, open);
  const uint32_t pass = ld32(o + 532);
  st32(o + 532, 0), st32(o + 540, pass);
  mark_page(base, open + 532), mark_page(base, open + 540);
  EndEffect(ctx, base, open);
  st32(at(base, kOpenState), 0), mark_page(base, kOpenState);
}
TT_INLINE uint32_t BeginEffect(PPCContext& ctx, uint8_t* base, uint32_t ref, uint32_t technique, bool keep) {
  const uint32_t place = (technique >> 16) & 0xFFFCu;
  uint32_t state = ld32(at(base, ref));
  uint32_t data = ld32(at(base, ld32(at(base, state + 512)) + place));
  const uint32_t passes = ld32(at(base, data + 4)), open = ld32(at(base, kOpenState));
  if (open != 0) [[unlikely]] {
    EndOpenEffect(ctx, base, open);
    state = ld32(at(base, ref));
    data = ld32(at(base, ld32(at(base, state + 512)) + place));
  }
  st32(at(base, kCurrentState), state), mark_page(base, kCurrentState);
  uint8_t* const s = at(base, state);
  st32(s + 692, keep ? 3 : 0), st32(s + 540, 0);
  if (keep) [[likely]] {
    straw(at(base, (state + 320) & ~15u), zero());
    REX_DCBZ128((state + 384) & ~127u);
  }
  st32(s + 516, data), st32(s + 520, technique);
  mark_page(base, state + (keep ? 320 : 516)), mark_page(base, state + 692);  // 376 bytes: two pages at most
  return passes;
}

// ---- a material and its effect -----------------------------------------------------------------------------------------------------
// A material (class 0x8202F29C in every call recorded): +0 its class, +4 bits 5-9 the bucket it is drawn in, bit 0 one drawn in bucket 0
// when it is forced on everything, +6 its effect, +8 its number in a list, +16 its effect's state, +32 the frame its constants were last
// sent in, +44, +64 -> its techniques.
constexpr uint32_t kMaterial = 0x825FBE48u;  // the material that is being drawn

// Of the class's table at `object`: the function at `entry`.
TT_INLINE uint32_t method(uint8_t* base, uint32_t object, uint32_t entry) { return ld32(at(base, ld32(at(base, object)) + entry)); }

// sub_820EFAD8 (entry +24): its technique, for a skinned model or not, in the game's present way of drawing. Returns the number of passes.
TT_INLINE uint32_t Begin(PPCContext& ctx, uint8_t* base, uint32_t material, uint32_t skinned, bool keep) {
  uint8_t* const m = at(base, material);
  const uint32_t way = ld32(at(base, 0x825D9178u));
  st32(at(base, kMaterial), material), mark_page(base, kMaterial);
  st32(m + 44, way), mark_page(base, material + 44);
  uint32_t group = ld32(at(base, 0x825D9BC4u));
  if (group == ~0u) group = ld32(at(base, 0x825D9BCCu - (ld32(at(base, 0x825FBFBCu)) != 0 ? 4u : 0u)));
  if (ld32(at(base, 0x825FBEFCu)) != 0 || ld32(at(base, 0x825FBE94u)) != 0) [[unlikely]] sub_8215B638(ctx, base);  // states held back
  const uint32_t technique = ld32(at(base, ld32(m + 64) + 4 * (4 * group + skinned)));
  return BeginEffect(ctx, base, material + 16, technique, keep);
}

// sub_820EF9F8 (+32): the pass's shaders and states, then the constants if the material's or the camera's have changed.
TT_INLINE void BeginPass(PPCContext& ctx, uint8_t* base, uint32_t material, uint32_t pass) {
  uint8_t* const current = at(base, kCurrentState);  // +0 the state, +4 whose constants were sent last, +8 the frame's stamp
  uint32_t state = ld32(current);
  ctx.r3.u64 = state;
  ctx.r4.u64 = ld32(at(base, ld32(at(base, state + 516)) + 4 * (pass + 3)));
  sub_82159148(ctx, base);
  uint8_t* const sent = at(base, material + 32);
  const uint32_t stamp = ld32(current + 8);
  const bool old = ld32(sent) != stamp;
  if (old) st32(sent, stamp), mark_page(base, material + 32);
  state = ld32(current);
  if (old || ld32(current + 4) != state) {
    st32(current + 4, state), mark_page(base, kCurrentState + 4);
    ctx.r3.u64 = state;
    sub_8215A370(ctx, base);
  }
}

// sub_820EFA98 (+36): the pass is the one before now.
TT_INLINE void EndPass(uint8_t* base) {
  const uint32_t state = ld32(at(base, kCurrentState));
  uint8_t* const s = at(base, state);
  const uint32_t pass = ld32(s + 532);
  st32(s + 532, 0), st32(s + 540, pass);
  mark_page(base, state + 532), mark_page(base, state + 540);
}

// sub_820EFBB8 (+28): the states go back to their defaults.
TT_INLINE void End(PPCContext& ctx, uint8_t* base) {
  st32(at(base, kMaterial), 0), mark_page(base, kMaterial);
  EndEffect(ctx, base, ld32(at(base, kCurrentState)));
  st32(at(base, kCurrentState), 0), mark_page(base, kCurrentState);
}

// sub_820F1A80, sub_820EE938 (entry +4 of a model): its geometry `k`: the vertex declaration if it is not the last one set, and the draw.
TT_INLINE void Geometry(PPCContext& ctx, uint8_t* base, uint32_t model, uint32_t k) {
  const uint8_t* const g = at(base, ld32(at(base, model + 4)) + 40 * k);
  const uint32_t declaration = ld32(g + 4);
  uint8_t* const last = at(base, 0x825FBD68u);  // the device, the last declaration
  if (declaration != ld32(last + 4)) {
    st32(last + 4, declaration), mark_page(base, 0x825FBD6Cu);
    ctx.r3.u64 = ld32(last), ctx.r4.u64 = declaration;
    sub_823588E0(ctx, base);
  }
  ctx.r4.u64 = g[37] != 0 ? ld32(at(base, 0x8261672Cu)) : 0;  // which of its two sets of vertices
  ctx.r3.u64 = ld32(g), ctx.r5.u64 = ld32(g + 32), ctx.r6.u64 = g[39];
  sub_820EE710(ctx, base);
}

// ---- one geometry, drawn now ---------------------------------------------------------------------------------------------------------
// sub_820EFC00 (entry +12 of a material), sub_820EFCB0 (+16, a skinned model): begin, for each pass begin pass, draw, end pass; end.
// keep: the states go back to their defaults at the end (not when the next geometry has the same effect).
// Skinned: `bones` matrices at `matrices`. For less than 512, if the game keeps the constants registers' owners (0x8261671F), all are
// marked as nobody's. The model's entry +8 sends the matrices; that of every model recorded is empty (sub_823C0438).
template <bool Skinned>
[[gnu::noinline]] inline void DrawGeometry(PPCContext& ctx, uint8_t* base, uint32_t material, uint32_t model, uint32_t k, bool keep,
                                           uint32_t matrices, uint32_t bones) {
  constexpr uint32_t kOwned = 0x8261671Eu, kOwners = 0x825FAF68u, kBones = 0x825D9BD8u;
  const uint8_t* const m = at(base, material);
  if constexpr (Skinned) {
    const bool owned = int32_t(bones) < 512 && *at(base, kOwned + 1) != 0;
    *at(base, kOwned) = owned, mark_page(base, kOwned);
    if (owned) {
      st32(at(base, kBones), bones), mark_page(base, kBones);
      if (bones < 512u) [[likely]] {
        std::memset(at(base, kOwners), 0xFF, 2 * bones);
        mark_page(base, kOwners);
        if (bones > 0x98 / 2) mark_page(base, kOwners + 0x98);
      } else {
        ctx.r3.u64 = kOwners, ctx.r4.u64 = 0xFFFF, ctx.r5.u64 = bones << 1;
        sub_824340A0(ctx, base);
      }
    }
  }
  uint32_t f = method(base, material, 24), passes;
  if (f == 0x820EFAD8u) [[likely]] {
    passes = Begin(ctx, base, material, Skinned, keep);
  } else {
    ctx.r3.u64 = material, ctx.r4.u64 = Skinned, ctx.r5.u64 = keep, ctx.r6.u64 = 0;
    CallGuest(ctx, base, f);
    passes = ctx.r3.u32;
  }
  for (int32_t pass = 0; pass < int32_t(passes); ++pass) {
    if constexpr (Skinned) {
      f = method(base, model, 8);
      if (f != 0x823C0438u) [[unlikely]] {
        ctx.r3.u64 = model, ctx.r4.u64 = k, ctx.r5.u64 = matrices, ctx.r6.u64 = bones;
        CallGuest(ctx, base, f);
      }
    }
    f = ld32(at(base, ld32(m) + 32));
    if (f == 0x820EF9F8u) [[likely]] {
      BeginPass(ctx, base, material, uint32_t(pass));
    } else {
      ctx.r3.u64 = material, ctx.r4.u64 = uint32_t(pass);
      CallGuest(ctx, base, f);
    }
    f = method(base, model, 4);
    if (f == 0x820F1A80u) [[likely]] {
      Geometry(ctx, base, model, k);
    } else {
      ctx.r3.u64 = model, ctx.r4.u64 = k;
      CallGuest(ctx, base, f);
    }
    f = ld32(at(base, ld32(m) + 36));
    if (f == 0x820EFA98u) [[likely]] {
      EndPass(base);
    } else {
      ctx.r3.u64 = material;
      CallGuest(ctx, base, f);
    }
  }
  f = ld32(at(base, ld32(m) + 28));
  if (f == 0x820EFBB8u) [[likely]] {
    End(ctx, base);
  } else {
    ctx.r3.u64 = material;
    CallGuest(ctx, base, f);
  }
  if constexpr (Skinned) *at(base, kOwned) = 0, mark_page(base, kOwned);
}

// ---- a model's geometries -------------------------------------------------------------------------------------------------------------
//   a model: +8 -> spheres (x, y, z, radius) around all of it and around each geometry, 0: always seen; +12 -> each geometry's material, a
//            halfword (a place in the group's table), +16 its bones, +19 the bone it hangs on, +21 skinned, +22 how many geometries
//   a group of materials: +8 -> its table
//   0x82616730  a material forced on everything (shadows, depth)    0x825FB5B0  a list: collect, do not draw
constexpr uint32_t kForced = 0x82616730u, kList = 0x825FB5B0u;

// What a walk over models draws: the materials of `group` that are in one bucket (as BucketBits gives it).
struct Walk {
  const uint8_t* group;
  uint32_t bits, lod, matrices;
};
// A bucket as bits 5-9 of a material's halfword +4, that halfword as it lies in memory: a geometry is passed over without a byte turned.
TT_INLINE uint32_t BucketBits(uint32_t bucket) { return bucket < 32 ? __builtin_bswap16(uint16_t(bucket << 5)) : ~0u; }
TT_INLINE bool InBucket(const uint8_t* material, uint32_t bits) {
  uint16_t word;
  std::memcpy(&word, material + 4, 2);
  return (word & __builtin_bswap16(0x3E0)) == bits;
}
TT_INLINE uint32_t MaterialOf(uint8_t* base, const uint8_t* group, const uint8_t* m, uint32_t i) {
  return ld32(at(base, ld32(group + 8) + 4 * ld16(at(base, ld32(m + 12) + 2 * i))));
}
// The model's first geometry from the i-th of `count` on that belongs in the bucket; `count` if none does. Nothing is written.
TT_INLINE uint32_t Find(uint8_t* base, const uint8_t* group, uint32_t bits, const uint8_t* m, uint32_t forced, uint32_t i, uint32_t count) {
  if (forced != 0) [[unlikely]] {
    const uint8_t* const f = at(base, forced);
    return ((f[5] & 1) != 0 ? bits == 0 : InBucket(f, bits)) ? i : count;
  }
  const uint8_t* const places = at(base, ld32(m + 12));
  const uint32_t table = ld32(group + 8);
  while (i < count && !InBucket(at(base, ld32(at(base, table + 4 * ld16(places + 2 * i)))), bits)) ++i;
  return i;
}

// sub_820F0B70: geometry `k` of a model at the end of its material's chain in the list that sub_820F0C20 draws (n_820F0C20.h). A
// material that is not in the list yet gets the next number.
inline void Collect(uint8_t* base, uint32_t list, uint32_t material, uint32_t model, uint32_t k) {
  uint8_t* const b = at(base, list);
  uint8_t* const number = at(base, material + 8);
  const uint32_t at_material = ld32(number), link = ld16(b + 12);
  if (at_material == 0) {
    const uint32_t n = ld16(b + 4), one = ld32(b) + 8 * n;
    uint8_t* const e = at(base, one);
    st32(number, n), st16(b + 4, n + 1);
    st32(e, material), st32(e + 4, link << 16 | link);
    mark_page(base, material + 8), mark_page(base, list + 4), mark_page(base, one);
  } else {
    const uint32_t one = ld32(b) + 8 * at_material;
    uint8_t* const e = at(base, one);
    const uint32_t ends = ld32(e + 4), last = ends & 0xFFFFu, first = ends >> 16;
    if (last != 0) {
      const uint32_t before = ld32(b + 8) + 8 * last;
      st16(at(base, before + 6), link), mark_page(base, before + 6);
    }
    st32(e + 4, (first != 0 ? first : link) << 16 | link), mark_page(base, one + 4);
  }
  const uint32_t place = ld32(b + 8) + 8 * link;
  uint8_t* const l = at(base, place);
  st16(b + 12, link + 1), st32(l, model), st32(l + 4, k << 16);
  mark_page(base, list + 12), mark_page(base, place);
}

// sub_82154218: whether the camera sees a sphere: 0 no, 1 a part of it, 2 all.
//   the camera (0x825FBE80 -> it): +256 world to view (rows), +832 near, +836 far, +868 the four sides, two factors each
// The centre goes to the view (z in front of the camera, positive) and has a signed distance to each of the six planes, positive
// outside: near - z, z - far, and x (or y) and z by a side's two factors. More than the radius outside one: not seen; less than the
// radius from one: a part. The radius is scaled by the length of the matrix's first row if that is not about 1.
//
// The game's sums have fused steps in double, each rounded to single: a chain of conversions, 100 cycles a sphere. But only three
// answers come out. So the distances are found in single precision, six at once, with a bound for how far the game's rounding and this
// one can lie apart (Visible); a distance closer to the radius than that is left to the game's own sums (VisibleExactly).
constexpr uint32_t kCamera = 0x825FBE80u;

[[gnu::noinline, gnu::cold]] inline uint32_t VisibleExactly(PPCContext& ctx, uint8_t* base, uint32_t sphere) {
  ctx.r3.u64 = ld32(at(base, kCamera)), ctx.r4.u64 = sphere, ctx.r5.u64 = 0;
  sub_82154218(ctx, base);
  return ctx.r3.u32;
}
#if defined(__aarch64__)
TT_INLINE f4 magnitude(f4 v) { return simde__m128_from_neon_f32(vabsq_f32(simde__m128_to_neon_f32(v))); }
TT_INLINE f4 evens(f4 a, f4 b) { return simde__m128_from_neon_f32(vuzp1q_f32(simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b))); }
TT_INLINE f4 odds(f4 a, f4 b) { return simde__m128_from_neon_f32(vuzp2q_f32(simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b))); }
#else
TT_INLINE f4 magnitude(f4 v) { return simde_mm_andnot_ps(splat(-0.0f), v); }
TT_INLINE f4 evens(f4 a, f4 b) { return simde_mm_shuffle_ps(a, b, 0x88); }
TT_INLINE f4 odds(f4 a, f4 b) { return simde_mm_shuffle_ps(a, b, 0xDD); }
#endif
[[gnu::noinline]] inline uint32_t Visible(PPCContext& ctx, uint8_t* base, uint32_t sphere) {
  const uint32_t camera = ld32(at(base, kCamera));
  const uint8_t* const c = at(base, camera);
  if ((camera & 15u) != 0) [[unlikely]] return VisibleExactly(ctx, base, sphere);
  const f4 r0 = ld(c + 256), r1 = ld(c + 272), r2 = ld(c + 288), r3 = ld(c + 304), p = ld(at(base, sphere)), one = ld(at(base, 0x8202D0BCu));
  ctx.fpscr.enableFlushMode();
  const f4 square = mul(r0, r0);
  const float length = (get<3>(square) + get<2>(square)) + (get<1>(square) + get<0>(square));
  f4 radius = p;
  if (length < ldf(at(base, 0x8207A308u)) || double(length) > std::bit_cast<double>(ld64(at(base, 0x8207A300u)))) [[unlikely]]
    radius = mul(p, splat(__builtin_sqrtf(length)));
  radius = lane<3>(radius);
  // The centre, z negative in front, and the sums of its terms' magnitudes.
  const f4 v = maddk<2>(r2, p, maddk<1>(r1, p, maddk<0>(r0, p, mulk<0>(r3, one)))), q = magnitude(p);
  const f4 size = maddk<2>(magnitude(r2), q, maddk<1>(magnitude(r1), q, maddk<0>(magnitude(r0), q, mulk<0>(magnitude(r3), magnitude(one)))));
  // The sides: along (x or y) * across + z * ahead.
  const f4 s = ld(c + 868), t = ld(c + 884), z = lane<2>(v), zsize = lane<2>(size);
  const f4 across = evens(s, t), ahead = odds(s, t);
  const f4 side = sub(mul(across, simde_mm_unpacklo_ps(v, v)), mul(ahead, z));
  const f4 side_size = madd(magnitude(across), simde_mm_unpacklo_ps(size, size), mul(magnitude(ahead), zsize));
  // near - z, z - far, twice.
  const f4 ends = ld(c + 832), both = simde_mm_movelh_ps(ends, ends);
  const f4 depth = bxor(add(both, z), make(0.0f, -0.0f, 0.0f, -0.0f)), depth_size = add(magnitude(both), zsize);
  // Each result has fewer than sixteen roundings of 2^-24 of its size, here and in the game: 2^-19 between them. Twice that, and
  // something for what is flushed to zero. A value that is no number fails every comparison and so is left to the game.
  const f4 unit = splat(0x1p-18f), least = splat(0x1p-90f), far_off = magnitude(radius);
  const f4 side_error = madd(add(side_size, far_off), unit, least), depth_error = madd(add(depth_size, far_off), unit, least);
  ctx.fpscr.disableFlushMode();
  const f4 a = sub(side, radius), b = sub(depth, radius);
  if (any(bor(gt(a, side_error), gt(b, depth_error)))) return 0;
  const f4 lowest_a = sub(magnitude(side), radius), lowest_b = sub(magnitude(depth), radius), no = zero();
  if (!all(band(gt(sub(no, side_error), a), gt(sub(no, depth_error), b)))) [[unlikely]] return VisibleExactly(ctx, base, sphere);
  if (all(band(gt(lowest_a, side_error), gt(lowest_b, depth_error)))) return 2;
  if (any(bor(gt(sub(no, side_error), lowest_a), gt(sub(no, depth_error), lowest_b)))) [[likely]] return 1;
  return VisibleExactly(ctx, base, sphere);
}

// The geometries of `model` that belong in the walk's bucket, from the i-th on, which does: into the list, or drawn now.
// Skinned: sub_820F1CD0 after its first match. Else sub_820F1A98 after its first match, or from the start for a model that is seen in
// part (spheres: -> the one around all of it): then each geometry's own sphere is asked before anything else of it is read.
template <bool Skinned>
[[gnu::noinline]] inline void DrawFrom(PPCContext& ctx, uint8_t* base, const Walk& w, uint32_t model, uint32_t bones, uint32_t i, uint32_t spheres) {
  const uint8_t* const m = at(base, model);
  uint32_t count = ld16(m + 22), list = ld32(at(base, kList)), forced = ld32(at(base, kForced));
  uint32_t asked = ~0u;  // the last geometry asked for, and the answer
  bool hidden = false;
  const auto ask = [&](uint32_t k) {
    if (asked != k) asked = k, hidden = Visible(ctx, base, ld32(m + 8) + 16 * (k + 1)) == 0;
    return hidden;
  };
  const auto next = [&](uint32_t k) {
    if (Skinned || spheres == 0) return Find(base, w.group, w.bits, m, forced, k, count);
    while (k < count && (ask(k) || Find(base, w.group, w.bits, m, forced, k, k + 1) != k)) ++k;
    return k;
  };
  if (!Skinned && spheres != 0) i = next(i);
  for (; i < count; count = ld16(m + 22), i = next(i + 1)) {
    const uint32_t material = forced != 0 ? forced : MaterialOf(base, w.group, m, i);
    if (list != 0) {
      Collect(base, list, material, model, i);
      continue;
    }
    // The next geometry is asked for before this one is drawn: the effect stays open for it only if it is seen.
    const bool more = i + 1 < count, gone = !Skinned && spheres != 0 && more && ask(i + 1);
    const uint8_t* const a = at(base, material);
    const bool last = !more || (forced == 0 && (gone || ld16(a + 6) != ld16(at(base, MaterialOf(base, w.group, m, i + 1)) + 6)));
    const uint32_t f = ld32(at(base, ld32(a) + (Skinned ? 16 : 12)));
    if (f == (Skinned ? 0x820EFCB0u : 0x820EFC00u)) [[likely]] {
      DrawGeometry<Skinned>(ctx, base, material, model, i, last, w.matrices, bones);
    } else {
      ctx.r3.u64 = material, ctx.r4.u64 = model, ctx.r5.u64 = i;
      if constexpr (Skinned)
        ctx.r6.u64 = w.matrices, ctx.r7.u64 = bones, ctx.r8.u64 = w.lod, ctx.r9.u64 = last;
      else
        ctx.r6.u64 = w.lod, ctx.r7.u64 = last;
      CallGuest(ctx, base, f);
    }
    forced = ld32(at(base, kForced));
    if constexpr (Skinned) list = ld32(at(base, kList));
  }
}

}  // namespace tt::native::draw
