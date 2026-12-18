namespace gtav::ptx {
namespace {

[[gnu::always_inline]] inline simde__m128 GuestVec(uint8_t* base, uint32_t address) {
  const uint32_t ea = address & ~0xFu;
  return simde_mm_castsi128_ps(REX_BSWAP128(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ea))));
}

[[gnu::always_inline]] inline bool AllLanes(simde__m128 mask) { return simde_mm_movemask_ps(mask) == 0xF; }

[[gnu::always_inline]] inline simde__m128 SplatInt(int32_t value) {
  return simde_mm_castsi128_ps(simde_mm_set1_epi32(value));
}

[[gnu::always_inline]] inline simde__m128 Refined(simde__m128 square, simde__m128 half) {
  simde__m128 r = REX_VRSQRTEFP(square);
  const simde__m128 t = simde_mm_mul_ps(square, simde_mm_mul_ps(r, r));
  r = REX_VMADDFP(r, REX_VNMSUBFP(half, t, half), r);
  return r;
}

[[gnu::always_inline]] inline simde__m128 ScaledRadius(uint8_t* base, uint32_t flags, uint32_t pos, simde__m128 radius) {
  simde__m128 scale;
  if ((flags & 1) || ((flags >> 2) & 1)) {
    const simde__m128i extent = simde_mm_castps_si128(GuestVec(base, pos + 64));
    const simde__m128 half = REX_VCFUX_N(simde_mm_set1_epi32(1), 1);
    const simde__m128i turned = simde_mm_alignr_epi8(extent, extent, 8);
    const simde__m128 a = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(extent, 0xFF));
    const simde__m128 b = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(extent, 0xAA));
    const simde__m128 c = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(turned, 0xFF));
    const simde__m128 d = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(turned, 0xAA));
    const simde__m128i ab = simde_mm_castps_si128(rex::ppc::vmx_max_ps(a, b));
    const simde__m128i cd = simde_mm_castps_si128(rex::ppc::vmx_max_ps(c, d));
    const simde__m128i merged = simde_mm_unpackhi_epi32(cd, ab);
    const simde__m128 pair = simde_mm_castsi128_ps(simde_mm_alignr_epi8(simde_mm_set1_epi32(0), merged, 8));
    const simde__m128 square = simde_mm_dp_ps(pair, pair, 0xFF);
    simde__m128 r = REX_VRSQRTEFP(square);
    const simde__m128 normal = simde_mm_cmpge_ps(square, SplatInt(0x00800000));
    const simde__m128 t = simde_mm_mul_ps(square, simde_mm_mul_ps(r, r));
    r = REX_VMADDFP(r, REX_VNMSUBFP(half, t, half), r);
    scale = simde_mm_and_ps(normal, simde_mm_mul_ps(square, r));
  } else if ((flags >> 1) & 1) {
    scale = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(GuestVec(base, pos + 64)), 0x0));
  } else {
    scale = simde_mm_set1_ps(1.0f);
  }
  return rex::ppc::vmx_max_ps(simde_mm_mul_ps(scale, radius), SplatInt(0x3D4CCCCD));
}


#define GTAV_PTX_SWIZZLE(v, order) \
  simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v), order))

bool SegmentHits(uint8_t* base, simde__m128 s, simde__m128 dir, simde__m128 p, simde__m128 n, simde__m128 v0,
                        simde__m128 v1, simde__m128 v2, bool quad, uint32_t poly, simde__m128 eps) {
  const simde__m128 zero = simde_mm_setzero_ps();
  const simde__m128 one = simde_mm_set1_ps(1.0f);
  const simde__m128 minus = simde_mm_cvtepi32_ps(simde_mm_set1_epi32(-1));
  const simde__m128 sv = simde_mm_sub_ps(s, v0);
  const simde__m128 far = simde_mm_dp_ps(simde_mm_sub_ps(p, v0), n, 0xEF);
  const simde__m128 near = simde_mm_dp_ps(sv, n, 0xEF);
  if (!AllLanes(simde_mm_cmpgt_ps(zero, simde_mm_mul_ps(near, far)))) return false;
  const simde__m128 d9c = GTAV_PTX_SWIZZLE(dir, 0x9C);
  const simde__m128 d78 = GTAV_PTX_SWIZZLE(dir, 0x78);
  const simde__m128 e2 = simde_mm_sub_ps(v2, v0);
  const simde__m128 e1 = simde_mm_sub_ps(v1, v0);
  const simde__m128 e2_78 = GTAV_PTX_SWIZZLE(e2, 0x78);
  const simde__m128 e2_9c = GTAV_PTX_SWIZZLE(e2, 0x9C);
  const simde__m128 c1 = REX_VNMSUBFP(e2_9c, d78, simde_mm_mul_ps(d9c, e2_78));
  const simde__m128 diff = simde_mm_sub_ps(near, far);
  simde__m128 rcp = REX_VREFP(diff);
  const simde__m128 det = simde_mm_dp_ps(e1, c1, 0xEF);
  const simde__m128 corr = REX_VNMSUBFP(diff, rcp, one);
  const simde__m128 sign = AllLanes(simde_mm_cmpgt_ps(det, zero)) ? one : minus;
  rcp = REX_VMADDFP(rcp, corr, rcp);
  const simde__m128 t = simde_mm_mul_ps(near, rcp);
  const simde__m128 e1_78 = GTAV_PTX_SWIZZLE(e1, 0x78);
  const simde__m128 u0 = simde_mm_dp_ps(sv, c1, 0xEF);
  const simde__m128 sv_9c = GTAV_PTX_SWIZZLE(sv, 0x9C);
  const simde__m128 sv_78 = GTAV_PTX_SWIZZLE(sv, 0x78);
  const simde__m128 e1_9c = GTAV_PTX_SWIZZLE(e1, 0x9C);
  const simde__m128 adet = simde_mm_mul_ps(det, sign);
  const simde__m128 c2 = REX_VNMSUBFP(e1_9c, sv_78, simde_mm_mul_ps(sv_9c, e1_78));
  const simde__m128 u = simde_mm_mul_ps(u0, sign);
  const simde__m128 v = simde_mm_mul_ps(simde_mm_dp_ps(dir, c2, 0xEF), sign);
  if (AllLanes(simde_mm_cmpgt_ps(zero, t))) return false;
  if (AllLanes(simde_mm_cmpgt_ps(t, one))) return false;
  if (AllLanes(simde_mm_cmpgt_ps(eps, adet))) return false;
  const bool outside = AllLanes(simde_mm_cmpgt_ps(zero, u)) || AllLanes(simde_mm_cmpgt_ps(u, adet)) ||
                       AllLanes(simde_mm_cmpgt_ps(zero, v)) ||
                       AllLanes(simde_mm_cmpgt_ps(simde_mm_add_ps(u, v), adet));
  if (!outside) return true;
  if (!quad) return false;
  const simde__m128 e3 = simde_mm_sub_ps(GuestVec(base, poly + 48), v0);
  const simde__m128 c3 = REX_VNMSUBFP(GTAV_PTX_SWIZZLE(e3, 0x9C), d78, simde_mm_mul_ps(d9c, GTAV_PTX_SWIZZLE(e3, 0x78)));
  const simde__m128 det2 = simde_mm_dp_ps(e2, c3, 0xEF);
  const simde__m128 sign2 = AllLanes(simde_mm_cmpgt_ps(det2, zero)) ? one : minus;
  const simde__m128 c4 = REX_VNMSUBFP(e2_9c, sv_78, simde_mm_mul_ps(sv_9c, e2_78));
  const simde__m128 u2 = simde_mm_mul_ps(simde_mm_dp_ps(sv, c3, 0xEF), sign2);
  const simde__m128 adet2 = simde_mm_mul_ps(det2, sign2);
  const simde__m128 v2b = simde_mm_mul_ps(simde_mm_dp_ps(dir, c4, 0xEF), sign2);
  if (AllLanes(simde_mm_cmpgt_ps(eps, adet2))) return false;
  if (AllLanes(simde_mm_cmpgt_ps(zero, u2)) || AllLanes(simde_mm_cmpgt_ps(u2, adet2))) return false;
  if (AllLanes(simde_mm_cmpgt_ps(zero, v2b))) return false;
  return !AllLanes(simde_mm_cmpgt_ps(simde_mm_add_ps(u2, v2b), adet2));
}


bool SphereMiss(uint8_t* base, simde__m128 p, uint32_t poly, uint32_t count, simde__m128 n, simde__m128 radius,
                uint32_t constants) {
  const simde__m128 zero = simde_mm_setzero_ps();
  const simde__m128 dist = simde_mm_dp_ps(n, simde_mm_sub_ps(p, GuestVec(base, poly)), 0xEF);
  const simde__m128 away =
      simde_mm_castsi128_ps(simde_mm_andnot_si128(simde_mm_set1_epi32(int(0x80000000u)), simde_mm_castps_si128(dist)));
  if (AllLanes(simde_mm_cmpgt_ps(away, radius))) return true;
  const simde__m128 n9c = GTAV_PTX_SWIZZLE(n, 0x9C);
  const simde__m128 n78 = GTAV_PTX_SWIZZLE(n, 0x78);
  int32_t sides[4] = {0, 0, 0, 0};
  bool inside = true;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t j = (i + 1) % count;
    const simde__m128 vi = GuestVec(base, poly + i * 16);
    const simde__m128 vj = GuestVec(base, poly + j * 16);
    const simde__m128 rel = simde_mm_sub_ps(p, vi);
    const simde__m128 edge = simde_mm_sub_ps(vj, vi);
    const simde__m128 cross =
        REX_VNMSUBFP(GTAV_PTX_SWIZZLE(edge, 0x9C), n78, simde_mm_mul_ps(n9c, GTAV_PTX_SWIZZLE(edge, 0x78)));
    sides[i] = 0;
    if (AllLanes(simde_mm_cmpge_ps(simde_mm_dp_ps(cross, rel, 0xEF), zero))) {
      sides[i] = 1;
      continue;
    }
    inside = false;
    if (AllLanes(simde_mm_cmpgt_ps(zero, simde_mm_dp_ps(edge, rel, 0xEF)))) {
      sides[i] = -1;
      continue;
    }
    const simde__m128 relj = simde_mm_sub_ps(p, vj);
    if (AllLanes(simde_mm_cmpgt_ps(simde_mm_dp_ps(edge, relj, 0xEF), zero))) {
      sides[i] = -2;
      continue;
    }
    if (AllLanes(simde_mm_cmpge_ps(zero, simde_mm_dp_ps(n, rel, 0xEF)))) continue;
    const simde__m128 length2 = simde_mm_dp_ps(edge, edge, 0xEF);
    const simde__m128 one = simde_mm_set1_ps(1.0f);
    const simde__m128 a = simde_mm_dp_ps(rel, rel, 0xEF);
    const simde__m128 b = simde_mm_dp_ps(relj, relj, 0xEF);
    const simde__m128 r2 = simde_mm_mul_ps(radius, radius);
    const simde__m128 two = rex::ppc::simde_mm_cvtepu32_ps_(simde_mm_set1_epi32(2));
    const simde__m128 quarter = simde_mm_castsi128_ps(REX_LOAD_SPLAT(constants - 0x7E77Cu));
    simde__m128 inv = REX_VREFP(length2);
    const simde__m128 diff = simde_mm_sub_ps(a, b);
    const simde__m128 sum = simde_mm_add_ps(a, b);
    const simde__m128 corr = REX_VNMSUBFP(length2, inv, one);
    const simde__m128 diff2 = simde_mm_mul_ps(diff, diff);
    const simde__m128 twice = simde_mm_mul_ps(two, sum);
    inv = REX_VMADDFP(inv, corr, inv);
    const simde__m128 base2 = simde_mm_sub_ps(twice, length2);
    const simde__m128 skew = simde_mm_mul_ps(diff2, inv);
    const simde__m128 square = simde_mm_mul_ps(quarter, simde_mm_sub_ps(base2, skew));
    return AllLanes(simde_mm_cmpgt_ps(square, r2));
  }
  if (inside) return false;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t j = (i + 1) % count;
    const bool corner = sides[i] == -2 ? sides[i] != sides[j] : (sides[j] == -1 && sides[i] != sides[j]);
    if (!corner) continue;
    const simde__m128 rel = simde_mm_sub_ps(p, GuestVec(base, poly + j * 16));
    return AllLanes(simde_mm_cmpgt_ps(simde_mm_dp_ps(rel, rel, 0xEF), simde_mm_mul_ps(radius, radius)));
  }
  return true;
}
}  // namespace

bool NoHit(PPCContext& ctx, uint8_t* base, uint32_t constants) {
  const uint32_t self = ctx.r3.u32, arg = ctx.r4.u32;
  const uint32_t owner = uint32_t(REX_LOAD_D_U32(arg, 0)), part = uint32_t(REX_LOAD_D_U32(arg, 8));
  const uint32_t state = part + 16, pos = part + 96;
  const uint32_t set = uint32_t(REX_LOAD_D_U32(owner, 392));
  if (!set) return true;
  const uint32_t count = uint32_t(REX_LOAD_D_U16(set, 4));
  if (!count) return true;
  const uint32_t flags = uint32_t(REX_LOAD_D_U32(state, 64));
  if (!((flags >> 3) & 1)) return true;

  const simde__m128 half = REX_VCFUX_N(simde_mm_set1_epi32(1), 1);
  const simde__m128 two = rex::ppc::simde_mm_cvtepu32_ps_(simde_mm_set1_epi32(2));
  const simde__m128 zero = simde_mm_setzero_ps();
  ctx.fpscr.enableFlushMode();

  const simde__m128 velocity = GuestVec(base, pos + 48);
  const simde__m128 speed2 = simde_mm_dp_ps(velocity, velocity, 0xEF);
  const simde__m128 newp = GuestVec(base, pos + 16);
  const uint32_t ra = self + 96;
  const simde__m128i rv = REX_SHUFFLE_TABLE(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ra & ~0xFu)),
                                            &VectorMaskL[(ra & 0xF) * 16]);
  const simde__m128 heading = simde_mm_mul_ps(velocity, Refined(speed2, half));
  const simde__m128 radius =
      ScaledRadius(base, flags, pos, simde_mm_castsi128_ps(simde_mm_shuffle_epi32(rv, 0xFF)));

  const simde__m128 oldp = GuestVec(base, pos);
  const simde__m128 moved = simde_mm_sub_ps(newp, oldp);
  const simde__m128 reach = simde_mm_mul_ps(two, radius);
  const simde__m128 moved2 = simde_mm_dp_ps(moved, moved, 0xEF);
  const simde__m128 inv = Refined(moved2, half);
  const simde__m128 normal = simde_mm_cmpge_ps(moved2, SplatInt(0x00800000));
  const simde__m128 length = simde_mm_and_ps(normal, simde_mm_mul_ps(moved2, inv));
  const bool swept = AllLanes(simde_mm_cmpgt_ps(length, reach));
  const simde__m128 unit = simde_mm_mul_ps(moved, inv);
  const simde__m128 lead = REX_VMADDFP(unit, radius, newp);
  const uint32_t ea = constants;
  const simde__m128 eps = GTAV_PTX_SWIZZLE(
      simde_mm_castsi128_ps(REX_SHUFFLE_TABLE(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ea & ~0xFu)),
                                              &VectorMaskL[(ea & 0xF) * 16])),
      0xFF);

  const uint32_t polys = uint32_t(REX_LOAD_D_U32(set, 0));
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t poly = polys + i * 64;
    const simde__m128 v0 = GuestVec(base, poly);
    const simde__m128 v1 = GuestVec(base, poly + 16);
    const simde__m128 v2 = GuestVec(base, poly + 32);
    const simde__m128i w0 = simde_mm_shuffle_epi32(simde_mm_castps_si128(v0), 0x0);
    const simde__m128i w1 = simde_mm_shuffle_epi32(simde_mm_castps_si128(v1), 0x0);
    const simde__m128i w2 = simde_mm_shuffle_epi32(simde_mm_castps_si128(v2), 0x0);
    const simde__m128 n = simde_mm_castsi128_ps(simde_mm_unpackhi_epi32(w1, simde_mm_unpackhi_epi32(w2, w0)));
    if (AllLanes(simde_mm_cmpge_ps(simde_mm_dp_ps(heading, n, 0xEF), zero))) continue;
    const bool quad = (uint32_t(REX_LOAD_D_U32(poly, 60)) & 0x100u) != 0;
    if (!swept) {
      if (SphereMiss(base, newp, poly, quad ? 4 : 3, n, radius, constants)) continue;
      return false;
    }
    if (SegmentHits(base, oldp, unit, lead, n, v0, v1, v2, quad, poly, eps)) return false;
  }
  return true;
}


bool PolygonMiss(PPCContext& ctx, uint8_t* base, uint32_t constants) {
  const uint32_t poly = ctx.r6.u32;
  ctx.fpscr.enableFlushMode();
  const simde__m128 newp = simde_mm_load_ps(ctx.v1.f32);
  const simde__m128 oldp = simde_mm_load_ps(ctx.v2.f32);
  const simde__m128 heading = simde_mm_load_ps(ctx.v3.f32);
  const simde__m128 radius = simde_mm_load_ps(ctx.v4.f32);
  const simde__m128 v0 = GuestVec(base, poly);
  const simde__m128 v1 = GuestVec(base, poly + 16);
  const simde__m128 v2 = GuestVec(base, poly + 32);
  const simde__m128i w0 = simde_mm_shuffle_epi32(simde_mm_castps_si128(v0), 0x0);
  const simde__m128i w1 = simde_mm_shuffle_epi32(simde_mm_castps_si128(v1), 0x0);
  const simde__m128i w2 = simde_mm_shuffle_epi32(simde_mm_castps_si128(v2), 0x0);
  const simde__m128 n = simde_mm_castsi128_ps(simde_mm_unpackhi_epi32(w1, simde_mm_unpackhi_epi32(w2, w0)));
  if (AllLanes(simde_mm_cmpge_ps(simde_mm_dp_ps(heading, n, 0xEF), simde_mm_setzero_ps()))) return true;
  const bool quad = (uint32_t(REX_LOAD_D_U32(poly, 60)) & 0x100u) != 0;
  if ((ctx.r7.u32 & 0xFF) == 0) return SphereMiss(base, newp, poly, quad ? 4 : 3, n, radius, constants);
  const simde__m128 half = REX_VCFUX_N(simde_mm_set1_epi32(1), 1);
  const simde__m128 moved = simde_mm_sub_ps(newp, oldp);
  const simde__m128 unit = simde_mm_mul_ps(moved, Refined(simde_mm_dp_ps(moved, moved, 0xEF), half));
  const simde__m128 lead = REX_VMADDFP(unit, radius, newp);
  const uint32_t ea = constants;
  const simde__m128 eps = GTAV_PTX_SWIZZLE(
      simde_mm_castsi128_ps(REX_SHUFFLE_TABLE(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ea & ~0xFu)),
                                              &VectorMaskL[(ea & 0xF) * 16])),
      0xFF);
  return !SegmentHits(base, oldp, unit, lead, n, v0, v1, v2, quad, poly, eps);
}

}  // namespace gtav::ptx
