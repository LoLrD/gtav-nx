// sub_82149CE8 - the box around one player, for the draw thread: what the player's shadow and reflection have to cover.
//
//   r4 = which player (0, 1)     r5 -> the answer: +0 the center, +16 the size, +32 zeros
//   r6 = above 0: only the part of the player the camera sees
//   Returns 1 (and three vectors 0) when there is no such player, else 0. Its one caller does not look at it.
//
//   0x82616810 -> the players' table: word 33 + who = a number, word 29 + that number -> the player
//   player +452 -> +172 -> +20 -> the bones' matrices (64 bytes each: three axes, then the place)
//   0x825D9300 + 200 * who: 25 pairs of bone numbers, the bones the skeleton's lines go between
//
// The box holds the places of those 50 bones and of eight more points that stand off a bone along its axes: two for the top of
// the head and three pairs around the head and the hips (Outer() below; sizes in meters).
//
// With r6 <= 0 the game first works out the camera's six planes (four sines and cosines, two divisions) and the inverse of the camera's
// matrix, for the cutting that then does not take place; it copies all the points to its stack and goes over them number by
// number, 348 compares and branches on doubles, each point stored and loaded again. None of the first part has a use, so it is not
// here. The rest is a least and a greatest of whole points, on four pairs of registers, as the points are read.
//
// With r6 > 0 (half the calls of a match; r6 = a light's number) the box holds what the camera sees: each of the 29 lines goes to camera
// space, is cut by six planes and comes back; a box is put around it, and sub_82148778 cuts that box's six faces by six planes, with
// the sines, the planes and the inverse worked out anew for each line. (A plane the light shines through from outside is left out.)
// Here the camera is made ready once, and a line that cannot change the result is not looked at: its own box, uncut, lies inside the
// box so far (Seen). In the recorded calls 4 to 10 of the 29 lines remain. They go the exact way (Line), the box by n_82148778's code.
//
// The game's compares let a NaN go by in their own way, and of two zeros take the later one. The vector minimum knows neither: when a
// side of the box is a NaN or (nearly) 0, all is gone over again as the game does it (Exact, SeenExact).
//
// Declined, before anything is written, and never seen: a light of that number does not exist, or the light leaves all six planes out.
// The game then goes by words of its stack that nobody has set.
//
// Checked beside the recorded calls: 1266 made from them with the camera moved, turned, zoomed or facing away, the light turned, and
// the picture's shape left to the game (+828 = 0). The game's branch for a cut line of three points cannot run: there are two or none.
//
// Cortex-A57 (llvm-mca, every line in the cache): r6 <= 0: 360 cycles; the game's code 2100, and some 700 more for the camera.
// r6 > 0: about 2700; the game's code more than 60000.
#pragma once
#include <limits>

#include "cpu/hot/natives/seen_box.h"

namespace tt::native {

namespace player_box_82149CE8 {

constexpr float kMost = std::numeric_limits<float>::max();
constexpr uint32_t kPlayers = 0x82616810u, kPairs = 0x825D9300u, kHipDepth = 0x825D8B54u;
constexpr uint32_t kMargin = 0x82616AF0u, kNothing = 0x82616B20u, kOnes = 0x825DB920u;
constexpr int kBonePairs = 25;

#if defined(__aarch64__)
// A NaN stays.
TT_INLINE f4 least(f4 a, f4 b) { return simde__m128_from_neon_f32(vminq_f32(simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b))); }
TT_INLINE f4 greatest(f4 a, f4 b) { return simde__m128_from_neon_f32(vmaxq_f32(simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b))); }
TT_INLINE f4 magnitude(f4 a) { return simde__m128_from_neon_f32(vabsq_f32(simde__m128_to_neon_f32(a))); }
#else
TT_INLINE f4 least(f4 a, f4 b) { return simde_mm_or_ps(simde_mm_min_ps(a, b), simde_mm_cmpunord_ps(a, b)); }
TT_INLINE f4 greatest(f4 a, f4 b) { return simde_mm_or_ps(simde_mm_max_ps(a, b), simde_mm_cmpunord_ps(a, b)); }
TT_INLINE f4 magnitude(f4 a) { return band(a, simde_mm_castsi128_ps(simde_mm_set1_epi32(0x7FFFFFFF))); }
#endif

struct Skeleton {
  const uint8_t* bones;
  const uint8_t* pairs;
  float hip_depth;

  TT_INLINE const uint8_t* Bone(int entry) const { return bones + (ld32(pairs + 4 * entry) << 6); }
  TT_INLINE f4 Place(int entry) const { return ld(Bone(entry) + 48); }

  // The four pairs of points that are not bones, in the game's order.
  TT_INLINE void Outer(f4 (&p)[8]) const {
    const uint8_t* const head = Bone(6);  // the fourth pair's first bone
    const uint8_t* const hip = Bone(3);   // the second pair's second bone
    const f4 head_x = ld(head), head_z = ld(head + 32), head_at = ld(head + 48);
    const f4 x = mul(ld(hip), splat(0.1f)), y = ld(hip + 16), z = ld(hip + 32), at = ld(hip + 48);
    const f4 first = Place(0), up = ld(Bone(1) + 16);
    p[0] = sub(add(first, mul(up, splat(0.12f))), mul(head_z, splat(0.1f)));
    p[1] = madd(head_z, splat(0.08f), add(first, mul(up, splat(0.06f))));
    const f4 front = add(at, mul(z, splat(0.07f)));
    const f4 near = sub(front, mul(y, splat(hip_depth))), far = sub(front, mul(y, splat(0.35f)));
    p[2] = add(near, x), p[3] = sub(near, x);
    p[4] = add(far, x), p[5] = sub(far, x);
    const f4 back = sub(sub(head_at, mul(head_z, splat(0.125f))), mul(y, splat(0.05f)));
    const f4 side = mul(head_x, splat(0.1f));
    p[6] = add(back, side), p[7] = sub(back, side);
  }
};

// The game's own order and compares, a number at a time.
[[gnu::noinline, gnu::cold]] inline void Exact(PPCContext& ctx, const Skeleton& s, f4& low, f4& high) {
  constexpr int kPoints = 2 * kBonePairs + 8;
  f4 outer[8];
  s.Outer(outer);
  float p[kPoints][4];
  for (int i = 0; i < 2 * kBonePairs; ++i) simde_mm_storeu_ps(p[i], s.Place(i));
  for (int i = 0; i < 8; ++i) simde_mm_storeu_ps(p[2 * kBonePairs + i], outer[i]);
  ctx.fpscr.disableFlushMode();
  double lo[3] = {kMost, kMost, kMost}, hi[3] = {-kMost, -kMost, -kMost};
  for (int i = 0; i < kPoints; ++i)
    for (int k = 0; k < 3; ++k) {
      const double v = p[i][k];
      if (!(lo[k] < v)) lo[k] = v;
      if (!(hi[k] > v)) hi[k] = v;
    }
  low = make(float(lo[0]), float(lo[1]), float(lo[2]), kMost), high = make(float(hi[0]), float(hi[1]), float(hi[2]), -kMost);
  ctx.fpscr.enableFlushMode();
}

TT_INLINE void Measure(PPCContext& ctx, const Skeleton& s, f4& low, f4& high) {
  f4 p[8];
  s.Outer(p);
  f4 l0 = least(p[0], p[4]), l1 = least(p[1], p[5]), l2 = least(p[2], p[6]), l3 = least(p[3], p[7]);
  f4 h0 = greatest(p[0], p[4]), h1 = greatest(p[1], p[5]), h2 = greatest(p[2], p[6]), h3 = greatest(p[3], p[7]);
  static_assert(kBonePairs % 2 == 1);
  for (int i = 0; i < 2 * kBonePairs - 2; i += 4) {
    const f4 a = s.Place(i), b = s.Place(i + 1), c = s.Place(i + 2), d = s.Place(i + 3);
    l0 = least(l0, a), l1 = least(l1, b), l2 = least(l2, c), l3 = least(l3, d);
    h0 = greatest(h0, a), h1 = greatest(h1, b), h2 = greatest(h2, c), h3 = greatest(h3, d);
  }
  const f4 a = s.Place(2 * kBonePairs - 2), b = s.Place(2 * kBonePairs - 1);
  l0 = least(l0, a), l1 = least(l1, b), h0 = greatest(h0, a), h1 = greatest(h1, b);
  low = least(least(l0, l1), least(l2, l3)), high = greatest(greatest(h0, h1), greatest(h2, h3));
  const f4 clear = splat(std::numeric_limits<float>::min());
  if ((bits(band(ge(magnitude(low), clear), ge(magnitude(high), clear))) & 7) != 7) [[unlikely]] return Exact(ctx, s, low, high);
  // The game starts from vectors of these, and its fourth number stays what it was.
  const f4 xyz = simde_mm_castsi128_ps(simde_mm_setr_epi32(-1, -1, -1, 0));
  low = sel(xyz, low, splat(kMost)), high = sel(xyz, high, splat(-kMost));
}

// ---- r6 > 0: only what the camera sees ----------------------------------------------------------------------------------------------
constexpr uint32_t kCameras = 0x826167FCu, kCamera = 0x825D48C4u;                       // -> +24 the cameras (912 bytes each); which one
constexpr uint32_t kInfinite = 0x82629FD0u, kNone = 0x82616B30u, kHalves = 0x825DB930u;  // for the unit vector
constexpr int kLines = kBonePairs + 4;

// The six planes a line is cut by, 5 cm outside the picture, four to a vector (the last two always say "inside").
struct Edges {
  seen_box::Plane plane[6];
  f4 x[2], y[2], z[2], d[2], left[2];
  uint32_t skip;
};
struct View {
  seen_box::Scene scene;
  seen_box::Back back;
  Edges edges;
  seen_box::Left left;  // the planes of the picture itself that are left out for the light's sake
  f4 rows[4];           // the camera, by rows
  f4 half;              // 1 / 2 by the game's estimate and one step
};
struct Part {
  f4 centre, half;
};

// The light's place or direction as the game makes it a unit vector. False: no light of that number.
TT_INLINE bool Light(uint8_t* base, uint32_t scene, int32_t number, f4& light) {
  const uint32_t all = ld32(at(base, scene + 8));
  const int32_t count = int32_t(ld32(at(base, all + 256)));
  for (int32_t i = 0; i < count; ++i) {
    const uint8_t* const one = at(base, all + 224u * uint32_t(i));
    if (int32_t(ld32(one + 484)) != number) continue;
    const f4 v = ld(at(base, (all + 224u * uint32_t(i) + 336u) & ~15u));
    const f4 x = lane<0>(v), y = lane<1>(v), z = lane<2>(v), length2 = dot3(x, y, z, x, y, z);
    f4 r = rsqrt(length2);
    r = sel(eq(r, ld(base + kInfinite)), ld(base + kNone), r);
    r = madd(nmsub(length2, mul(r, r), ld(base + kOnes)), mul(ld(base + kHalves), r), r);
    light = mul(v, r);
    return true;
  }
  return false;
}

TT_INLINE float Aspect(const uint8_t* camera) {
  const float given = ldf(camera + 828), height = ldf(camera + 804);
  if (given != 0.0f) return given;
  if (height == 0.0f) return 1.0f;
  return (float(int32_t(ld32(camera + 816))) * ldf(camera + 800)) / (float(int32_t(ld32(camera + 820))) * height);
}

TT_INLINE void Prepare(PPCContext& ctx, uint8_t* base, f4 light, View& v) {
  using namespace seen_box;
  const uint32_t camera = ld32(at(base, ld32(base + kCameras) + 24)) + 912u * ld32(base + kCamera);
  const uint8_t* const c = at(base, camera);
  ctx.fpscr.disableFlushMode();
  const float aspect = Aspect(c);
  Look(ctx, base, at(base, (camera + 64u) & ~15u), ldf(c + 832), ldf(c + 836), ldf(c + 824), aspect, v.scene, v.back);
  for (uint32_t i = 0; i < 4; ++i) v.rows[i] = ld(at(base, (camera + 64u + 16u * i) & ~15u));
  Plane picture[6];
  Planes(v.scene, 0.0f, picture);
  v.left = LeftMasks(LeftOut(picture, light));
  Edges& e = v.edges;
  Planes(v.scene, 0.05f, e.plane);
  e.skip = LeftOut(e.plane, light);
  const Plane* const p = e.plane;
  e.x[0] = make(p[0].x, p[1].x, p[2].x, p[3].x), e.x[1] = make(p[4].x, p[5].x, 0.0f, 0.0f);
  e.y[0] = make(p[0].y, p[1].y, p[2].y, p[3].y), e.y[1] = make(p[4].y, p[5].y, 0.0f, 0.0f);
  e.z[0] = make(p[0].z, p[1].z, p[2].z, p[3].z), e.z[1] = make(p[4].z, p[5].z, 0.0f, 0.0f);
  e.d[0] = make(p[0].d, p[1].d, p[2].d, p[3].d), e.d[1] = make(p[4].d, p[5].d, 0.0f, 0.0f);
  const auto mask = [&](int k) { return -int((e.skip >> k) & 1u); };
  e.left[0] = simde_mm_castsi128_ps(simde_mm_setr_epi32(mask(0), mask(1), mask(2), mask(3)));
  e.left[1] = simde_mm_castsi128_ps(simde_mm_setr_epi32(mask(4), mask(5), 0, 0));
  const f4 two = splat(2.0f), guess = rcp(two);
  v.half = madd(guess, nmsub(guess, two, ld(base + kOnes)), guess);
}

// A line (in camera space) by the planes one after the other. False: nothing is left.
[[gnu::noinline]] inline bool CutLine(const Edges& e, f4& a, f4& b) {
  using seen_box::Now;
  for (int k = 0; k < 6; ++k) {
    if ((e.skip >> k) & 1) continue;
    const float da = Now(e.plane[k], get<0>(a), get<1>(a), get<2>(a)), db = Now(e.plane[k], get<0>(b), get<1>(b), get<2>(b));
    const bool a_in = da <= 0.0f, b_in = db <= 0.0f;
    if (a_in && b_in) continue;
    if (!a_in && !b_in) return false;
    (a_in ? b : a) = add(a, mul(sub(b, a), splat(da / (da - db))));
  }
  return true;
}

// One line between two points: the box around it (16, 10 and 16 cm larger than the line), as far as the camera sees it. `any` is set
// for a line that is still there after its own cut, even if nothing of the box is: so does the game.
TT_INLINE bool Line(View& v, f4 from, f4 to, Part& part, bool& any) {
  using namespace seen_box;
  const Back& s = v.back;
  const Edges& e = v.edges;
  const auto distance = [&](f4 p, int k) __attribute__((always_inline)) {  // the same fused steps as in Now
    return add(Fused(e.x[k], lane<0>(p), Fused(e.y[k], lane<1>(p), mulk<2>(e.z[k], p))), e.d[k]);
  };
  const auto eye = [&](f4 p) __attribute__((always_inline)) { return add(add(mulk<0>(s.i0, p), mulk<1>(s.i1, p)), add(mulk<2>(s.i2, p), s.i3)); };
  f4 a = eye(from), b = eye(to);
  const f4 none = zero();
  const f4 first = band(ge(none, distance(a, 0)), ge(none, distance(b, 0))), second = band(ge(none, distance(a, 1)), ge(none, distance(b, 1)));
  if (~Lanes(band(bor(first, e.left[0]), bor(second, e.left[1]))) != 0) [[unlikely]]
    if (!CutLine(e, a, b)) return false;
  any = true;
  const auto world = [&](f4 p) __attribute__((always_inline)) {
    return add(add(mulk<0>(v.rows[0], p), mulk<1>(v.rows[1], p)), add(mulk<2>(v.rows[2], p), v.rows[3]));
  };
  a = world(a), b = world(b);
  Bounds seen;
  if (!See<true>(v.scene, s, mul(add(a, b), v.half), add(magnitude(sub(a, b)), make(0.16f, 0.1f, 0.16f, 0.0f)), v.left, seen)) return false;
  part.centre = mul(add(seen.least, seen.greatest), splat(0.5f));
  part.half = mul(sub(seen.greatest, seen.least), splat(0.5f));
  return true;
}

// All lines in the game's order, every corner of every box by its compares. False: the camera sees none of them.
[[gnu::noinline, gnu::cold]] inline bool SeenExact(PPCContext& ctx, View& v, const f4 (*points)[2], f4& low, f4& high) {
  double lo[3] = {kMost, kMost, kMost}, hi[3] = {-kMost, -kMost, -kMost};
  bool any = false;
  for (int i = 0; i < kLines; ++i) {
    Part part;
    if (!Line(v, points[i][0], points[i][1], part, any)) continue;
    float c[4], h[4];
    simde_mm_storeu_ps(c, part.centre), simde_mm_storeu_ps(h, part.half);
    ctx.fpscr.disableFlushMode();
    for (int corner = 0; corner < 8; ++corner)
      for (int k = 0; k < 3; ++k) {
        const bool plus = k == 2 ? corner < 4 : (corner >> k) & 1;
        const double value = plus ? c[k] + h[k] : -h[k] + c[k];
        if (!(lo[k] < value)) lo[k] = value;
        if (!(hi[k] > value)) hi[k] = value;
      }
    ctx.fpscr.enableFlushMode();
  }
  low = make(float(lo[0]), float(lo[1]), float(lo[2]), kMost), high = make(float(hi[0]), float(hi[1]), float(hi[2]), -kMost);
  return any;
}

// The box around all lines' boxes. A line whose own box, uncut, lies a millimetre inside the box so far cannot change it: a cut only
// makes a box smaller, and the way to the camera and back moves a point by less than that (with a camera that only turns and
// places within 64 m). So the lines at the six ends go first, and most of the others need no more than a comparison.
TT_INLINE bool Seen(PPCContext& ctx, uint8_t* base, const Skeleton& s, View& v, f4& low, f4& high) {
  using namespace seen_box;
  const f4 xyz = simde_mm_castsi128_ps(simde_mm_setr_epi32(-1, -1, -1, 0));
  const f4 reach = make(0.081f, 0.051f, 0.081f, 0.0f);
  f4 points[kLines][2], box[kLines][2], outer[8];
  s.Outer(outer);
  f4 l = splat(kMost), h = splat(-kMost);
  i4 at_low = simde_mm_setzero_si128(), at_high = at_low, number = at_low;
  for (int i = 0; i < kLines; ++i) {
    const bool bone = i < kBonePairs;
    const f4 a = bone ? s.Place(2 * i) : outer[2 * (i - kBonePairs)], b = bone ? s.Place(2 * i + 1) : outer[2 * (i - kBonePairs) + 1];
    points[i][0] = a, points[i][1] = b;
    const f4 from = sub(least(a, b), reach), to = add(greatest(a, b), reach);
    box[i][0] = from, box[i][1] = to;
    at_low = simde_mm_castps_si128(sel(gt(l, from), simde_mm_castsi128_ps(number), simde_mm_castsi128_ps(at_low)));
    at_high = simde_mm_castps_si128(sel(gt(to, h), simde_mm_castsi128_ps(number), simde_mm_castsi128_ps(at_high)));
    l = least(l, from), h = greatest(h, to);
    number = simde_mm_add_epi32(number, simde_mm_set1_epi32(1));
  }
  const Scene& c = v.scene;
  const f4 turns = greatest(greatest(Abs(c.cx), Abs(c.cy)), Abs(c.cz));  // three axes, then the place
  const f4 limit = make(1.01f, 1.01f, 1.01f, 64.0f);
  const bool plain = v.back.usual && std::fabs(v.back.det - 1.0f) < 0.01f && all(ge(limit, turns)) &&
                     (bits(band(gt(splat(64.0f), magnitude(l)), gt(splat(64.0f), magnitude(h)))) & 7) == 7;
  if (!plain) [[unlikely]] return SeenExact(ctx, v, points, low, high);

  low = splat(kMost), high = splat(-kMost);
  uint32_t done = 0;
  bool any = false;
  const auto take = [&](uint32_t i) {
    done |= 1u << i;
    Part part;
    if (!Line(v, points[i][0], points[i][1], part, any)) return;
    low = least(low, sub(part.centre, part.half)), high = greatest(high, add(part.centre, part.half));
  };
  uint32_t ends[8];
  simde_mm_storeu_si128(ends, at_low), simde_mm_storeu_si128(ends + 4, at_high);
  uint32_t todo = (1u << ends[0]) | (1u << ends[1]) | (1u << ends[2]) | (1u << ends[4]) | (1u << ends[5]) | (1u << ends[6]);
  for (; todo != 0; todo &= todo - 1) take(uint32_t(__builtin_ctz(todo)));
  for (uint32_t i = 0; i < kLines; ++i) {
    if ((done >> i) & 1) continue;
    if ((bits(band(gt(box[i][0], low), gt(high, box[i][1]))) & 7) != 7) take(i);
  }
  if (!any) return false;
  // A side at 0 (of which sign?) or no number at all: as the game does it.
  const f4 clear = splat(std::numeric_limits<float>::min());
  if ((bits(band(ge(magnitude(low), clear), ge(magnitude(high), clear))) & 7) != 7) [[unlikely]] return SeenExact(ctx, v, points, low, high);
  low = sel(xyz, low, splat(kMost)), high = sel(xyz, high, splat(-kMost));
  return true;
}

}  // namespace player_box_82149CE8

inline bool n_82149CE8(PPCContext& ctx, uint8_t* base) {
  using namespace player_box_82149CE8;
  const int32_t number_of_light = ctx.r6.s32;
  const uint32_t who = ctx.r4.u32, answer = ctx.r5.u32 & ~15u, players = ld32(base + kPlayers);
  uint8_t* const out = at(base, answer);
  const uint32_t number = ld32(at(base, players + 4 * (who + 33)));
  const uint32_t player = ld32(at(base, players + 4 * (number + 29)));
  const auto nothing = [&]() {
    const f4 none = ldraw(base + kNothing);
    card(base, answer, 48);
    straw(out, none), straw(out + 16, none), straw(out + 32, zero());
    ctx.r3.u64 = 1;
    return true;
  };
  if (player == 0) [[unlikely]] return nothing();
  const uint32_t bones = ld32(at(base, ld32(at(base, ld32(at(base, player + 452)) + 172)) + 20));
  ctx.fpscr.enableFlushMode();
  const Skeleton skeleton{at(base, bones & ~15u), base + kPairs + 200u * who, ldf(base + kHipDepth)};
  f4 low, high;
  if (number_of_light > 0) {
    f4 light;
    if (!Light(base, ctx.r3.u32, number_of_light, light)) [[unlikely]] return false;
    View view;
    Prepare(ctx, base, light, view);
    if (view.edges.skip == 63) [[unlikely]] return false;
    if (!Seen(ctx, base, skeleton, view, low, high)) [[unlikely]] return nothing();
  } else {
    Measure(ctx, skeleton, low, high);
  }
  card(base, answer, 48);
  const f4 two = splat(2.0f), guess = rcp(two);
  const f4 half = madd(guess, nmsub(guess, two, ld(base + kOnes)), guess);
  st(out + 16, add(sub(high, low), ld(base + kMargin)));
  st(out, mul(add(high, low), half));
  straw(out + 32, zero());
  ctx.r3.u64 = 0;
  return true;
}

}  // namespace tt::native
