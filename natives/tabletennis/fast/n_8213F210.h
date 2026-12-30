// sub_8213F210 - the draw thread draws a character's (or a place's) meshes with one effect, those of some materials only.
//
//   r3 = the models: +0 -> a list of pointers, +4 how many (halfword)      r5 -> +8: the materials, a pointer each
//   r4 = the effect (virtual: 24 begin, 28 end, 32 begin a pass, 36 end it)
//   r6 = the matrix of the models that have no skin                        r7 = the material groups to draw, a bit each
//   model:    +0 its functions, +4 -> its meshes (40 bytes each), +12 -> the number of each mesh's material (halfwords),
//             +21 byte: has a skin, +22 how many meshes (halfword)
//   material: +4 halfword, bits 5 to 9: its group
//   mesh:     +0 -> its buffers, +4 the vertex declaration, +32 -> a second vertex buffer or 0, +37, +39 bytes: which first buffer
//   buffers:  +0 -> the vertices, +16 -> the indices, +48 -> other vertices, +54 how many indices, +64 the kind (halfwords)
//   a vertex buffer: +16 the resource, +212 the stride. An index buffer: +12 the resource.
//
// The models without a skin come first, under the matrix r6 and the effect's first technique, once for each of its passes (two at
// the most); then the ones with a skin, whose vertices the bones place, under the identity and the second technique, its first pass.
// A technique is begun with the first mesh that is drawn, not before.
//
// What runs: 16 models with 25 meshes, or 62 with 75, of which 22 or 23 are drawn. Every mesh is seven or eight cache lines at the
// end of a chain of pointers (list, model, number, material; mesh, buffers, vertices and indices). The game walks all the
// models twice and follows each chain to its end, one after the other, so it waits for memory at every step, and each mesh is a
// virtual call through three small functions with their frames, registers in memory. Here:
//   - one walk does both kinds. It goes link by link for all models at once: the lines of the next link are asked for while this link is
//     read, so the waits overlap. What it finds is two short lists of meshes to draw, on the host's stack.
//   - the three functions behind the virtual call (sub_820F1A80, sub_820EE938, sub_820EE710) are written into the loop, and it has
//     the lines of the buffers of a mesh asked for four meshes ahead.
//   - the effect's four functions are written in as well (sub_820EFAD8, sub_820EF9F8, sub_820EFA98, sub_820EFBB8).
//
// The lists are read once, before anything is drawn; the game reads them again as it goes. Nothing that runs here writes to a model,
// a mesh's number or a material: matrices go to the effects' variables, the rest to the device.
//
// Declined, before anything is written: a model whose draw function is another one, an effect with other functions, more than
// kModels models or kMeshes meshes.
//
// Cortex-A57 (llvm-mca, every line in the cache), without the renderer's functions: a drawn mesh 60 to 75 cycles, the game's code
// 127; a model that is not drawn 27, the game's 50. That is some 1500 cycles a call against 2750, or 2700 against 4950 for the 62.
// The waits for memory come on top, and are what the walk is arranged for.
#pragma once

REX_EXTERN(sub_82153DC0);
REX_EXTERN(sub_820FD520);
REX_EXTERN(sub_82159148);
REX_EXTERN(sub_8215A1F0);
REX_EXTERN(sub_8215A370);
REX_EXTERN(sub_8215B490);
REX_EXTERN(sub_8215B638);
REX_EXTERN(sub_823575F8);
REX_EXTERN(sub_823576F0);
REX_EXTERN(sub_823588E0);
REX_EXTERN(sub_82359010);
void TtUnbindStream1(PPCRegister& r31);  // the renderer's SetStreamSource(1, none), in the place of the game's inlined one

namespace tt::native {

namespace meshes_8213F210 {

constexpr uint32_t kModels = 256, kMeshes = 512;
constexpr uint32_t kDevice = 0x825FBD68u, kDeclaration = 0x825FBD6Cu;      // the device; the declaration it has
constexpr uint32_t kEffectNow = 0x825FBE48u, kTechniqueNow = 0x825FC02Cu;  // what is begun
constexpr uint32_t kPassOwner = 0x825FC030u, kFrame = 0x825FC034u;         // whose variables the device has, and since when
constexpr uint32_t kViewport = 0x825FBE80u, kMatrices = 0x8261675Cu, kIdentity = 0x825DB960u;

TT_INLINE uint32_t global(uint8_t* base, uint32_t ea) { return ld32(base + ea); }
// The program's own variables: the renderer never reads those pages, so only the bench wants their cards marked.
TT_INLINE void set_global(uint8_t* base, uint32_t ea, uint32_t v) {
  st32(base + ea, v);
#if !defined(__aarch64__)
  rex::memory::MarkStoreCardsAt(base, ea, 4);
#endif
}
TT_INLINE uint64_t ld64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return __builtin_bswap64(v);
}

struct Meshes {
  uint32_t count[2] = {0, 0};  // without, with a skin
  uint32_t mesh[2][kMeshes];
};

// The walk. False: not one of these models, or too many.
[[gnu::noinline]] inline bool Collect(uint8_t* base, uint32_t models, uint32_t materials_of, uint32_t groups, Meshes& out) {
  const uint8_t* const head = at(base, models);
  const uint32_t n = ld16(head + 4);
  if (n > kModels) [[unlikely]] return false;
  uint32_t model[kModels];
  uint32_t m = 0;
  if (n != 0) {
    const uint8_t* const list = at(base, ld32(head));
    prefetch(list + 64), prefetch(list + 128);
    for (uint32_t i = 0; i < n; ++i) {
      const uint32_t ea = ld32(list + 4 * i);
      model[m] = ea, m += ea != 0;
      const uint8_t* const p = at(base, ea);
      prefetch(p), prefetch(p + 40);  // the model, and its first mesh behind it
    }
  }
  struct Candidate {
    uint32_t material, mesh;
  };
  Candidate candidate[kMeshes];  // the ones without a skin from the front, the others from the back
  uint32_t front = 0, back = kMeshes;
  const uint8_t* const materials = at(base, ld32(at(base, materials_of) + 8));
  uint32_t functions = 0;
  for (uint32_t i = 0; i < m; ++i) prefetch(at(base, ld32(at(base, model[i]) + 12)));
  for (uint32_t i = 0; i < m; ++i) {
    const uint8_t* const p = at(base, model[i]);
    if (const uint32_t f = ld32(p); f != functions) [[unlikely]] {
      if (ld32(at(base, f) + 4) != 0x820F1A80u) return false;
      functions = f;
    }
    const uint32_t meshes = ld16(p + 22);
    if (meshes > back - front) [[unlikely]] return false;
    const uint8_t* const number = at(base, ld32(p + 12));
    uint32_t mesh = ld32(p + 4);
    const bool skin = p[21] != 0;
    for (uint32_t j = 0; j < meshes; ++j, mesh += 40) {
      const uint32_t material = ld32(materials + 4 * uint64_t(ld16(number + 2 * j)));
      prefetch(at(base, material) + 4);
      candidate[skin ? --back : front++] = {material, mesh};
    }
  }
  const auto choose = [&](const Candidate& c, uint32_t kind) {
    const uint32_t group = (ld16(at(base, c.material) + 4) >> 5) & 31u;
    prefetch(at(base, c.mesh));
    out.mesh[kind][out.count[kind]] = c.mesh;
    out.count[kind] += (groups >> group) & 1u;
  };
  for (uint32_t i = 0; i < front; ++i) choose(candidate[i], 0);
  for (uint32_t i = kMeshes; i > back; --i) choose(candidate[i - 1], 1);
  return true;
}

struct Drawer {
  PPCContext& ctx;
  uint8_t* const base;
  const uint32_t effect;

  // Begin: technique `skin` of the effect. Returns how many passes it has.
  [[gnu::noinline]] int32_t Begin(uint32_t skin) {
    uint8_t* const e = at(base, effect);
    const uint32_t frame = global(base, 0x825D9178u);
    set_global(base, kEffectNow, effect);
    st32(e + 44, frame), card(base, effect + 44, 4);
    uint32_t variant = global(base, 0x825D9BC4u);
    if (variant == 0xFFFFFFFFu) variant = global(base, 0x825FBFBCu) != 0 ? global(base, 0x825D9BC8u) : global(base, 0x825D9BCCu);
    if ((global(base, 0x825FBEFCu) | global(base, 0x825FBE94u)) != 0) {
      ctx.r3.u64 = effect, ctx.r4.u64 = skin, ctx.r5.u64 = 1, ctx.r6.u64 = 0;
      sub_8215B638(ctx, base);
    }
    ctx.r3.u64 = effect + 16u;
    ctx.r4.u64 = ld32(at(base, ld32(e + 64) + 4 * (4 * variant + skin)));
    ctx.r5.u64 = 1;
    sub_8215B490(ctx, base);
    return ctx.r3.s32;
  }
  [[gnu::noinline]] void BeginPass(uint32_t pass) {
    uint8_t* const e = at(base, effect);
    const uint32_t technique = global(base, kTechniqueNow);
    ctx.r3.u64 = technique;
    ctx.r4.u64 = ld32(at(base, ld32(at(base, technique) + 516) + 4 * (pass + 3)));
    sub_82159148(ctx, base);
    // The effect's variables go to the device unless it has them already.
    const uint32_t frame = global(base, kFrame);
    const bool stale = ld32(e + 32) != frame;
    if (stale) st32(e + 32, frame), card(base, effect + 32, 4);
    const uint32_t owner = global(base, kTechniqueNow);
    if (!stale && global(base, kPassOwner) == owner) return;
    set_global(base, kPassOwner, owner);
    ctx.r3.u64 = owner;
    sub_8215A370(ctx, base);
  }
  [[gnu::noinline]] void EndPass() {
    const uint32_t technique = global(base, kTechniqueNow);
    uint8_t* const t = at(base, technique);
    const uint32_t pass = ld32(t + 532);
    st32(t + 532, 0), st32(t + 540, pass), card(base, technique + 532, 12);
  }
  [[gnu::noinline]] void End() {
    set_global(base, kEffectNow, 0);
    ctx.r3.u64 = global(base, kTechniqueNow);
    sub_8215A1F0(ctx, base);
    set_global(base, kTechniqueNow, 0);
  }

  // One mesh, and the lines of a later one. The device's fields are the renderer's: nothing of it is kept over a call.
  TT_INLINE void Draw(uint32_t mesh) {
    const uint8_t* const m = at(base, mesh);
    const uint32_t declaration = ld32(m + 4);
    if (declaration != global(base, kDeclaration)) {
      set_global(base, kDeclaration, declaration);
      ctx.r3.u64 = global(base, kDevice), ctx.r4.u64 = declaration;
      sub_823588E0(ctx, base);
    }
    const uint32_t which = m[37] == 0 ? 0u : global(base, 0x8261672Cu), second = ld32(m + 32);
    const uint8_t* const buffers = at(base, ld32(m));
    const uint8_t* const vertices = at(base, ld32(m[39] == 0 ? at(base, ld32(m) + 4 * which) : buffers + 48));
    const uint32_t device = global(base, kDevice);
    ctx.r3.u64 = device;
    ctx.r4.u64 = ld32(at(base, ld32(at(base, ld32(m) + 4 * (which + 4)))) + 12);
    sub_823576F0(ctx, base);
    ctx.r3.u64 = device, ctx.r4.u64 = 0, ctx.r5.u64 = ld32(vertices + 16), ctx.r6.u64 = 0, ctx.r7.u64 = ld32(vertices + 212);
    sub_823575F8(ctx, base);
    if (second == 0) [[likely]] {
      PPCRegister r;
      r.u64 = device;
      TtUnbindStream1(r);
    } else {
      const uint8_t* const v = at(base, second);
      ctx.r3.u64 = device, ctx.r4.u64 = 1, ctx.r5.u64 = ld32(v + 16), ctx.r6.u64 = 0, ctx.r7.u64 = ld32(v + 212);
      sub_823575F8(ctx, base);
    }
    ctx.r3.u64 = global(base, kDevice), ctx.r4.u64 = ld16(buffers + 64), ctx.r5.u64 = 0, ctx.r6.u64 = 0, ctx.r7.u64 = ld16(buffers + 54);
    sub_82359010(ctx, base);
  }
  [[gnu::noinline]] void DrawApart(uint32_t mesh) { Draw(mesh); }
  // The buffers' own lines: asked for once the line that points to them is here.
  TT_INLINE void Buffers(uint32_t mesh) {
    const uint8_t* const b = at(base, ld32(at(base, mesh)));
    prefetch(b), prefetch(b + 64);
  }
  TT_INLINE void Contents(uint32_t mesh) {
    const uint8_t* const b = at(base, ld32(at(base, mesh)));
    const uint8_t* const v = at(base, ld32(b));
    prefetch(v + 16), prefetch(v + 212), prefetch(at(base, ld32(b + 16)) + 12);
  }
};

}  // namespace meshes_8213F210

inline bool n_8213F210(PPCContext& ctx, uint8_t* base) {
  using namespace meshes_8213F210;
  const uint32_t matrix = ctx.r6.u32;
  Drawer d{ctx, base, ctx.r4.u32};
  const uint8_t* const functions = at(base, ld32(at(base, d.effect))) + 24;
  if (ld64(functions) != 0x820EFAD8820EFBB8u || ld64(functions + 8) != 0x820EF9F8820EFA98u) [[unlikely]] return false;
  Meshes meshes;
  if (!Collect(base, ctx.r3.u32, ctx.r5.u32, ctx.r7.u32, meshes)) [[unlikely]] return false;

  const uint64_t caller = ctx.r1.u64;
  ctx.r1.u64 = uint32_t(caller) - 336u;
  const auto place = [&](uint32_t ea) {
    ctx.r3.u64 = global(base, kViewport), ctx.r4.u64 = ea, ctx.r5.u64 = ea;
    sub_82153DC0(ctx, base);
  };
  place(matrix);
  for (uint32_t i = 0; i < meshes.count[0]; ++i) d.Buffers(meshes.mesh[0][i]);
  for (uint32_t i = 0; i < meshes.count[1]; ++i) d.Buffers(meshes.mesh[1][i]);
  ctx.r5.u64 = at(base, global(base, 0x8272A724u))[8] == 0;
  ctx.r3.u64 = global(base, kMatrices), ctx.r4.u64 = matrix;
  sub_820FD520(ctx, base);

  constexpr uint32_t kAhead = 4;
  if (const uint32_t n = meshes.count[0]; n != 0) {
    const uint32_t* const mesh = meshes.mesh[0];
    for (uint32_t i = 0; i < n && i < kAhead; ++i) d.Contents(mesh[i]);
    const int32_t passes = d.Begin(0);
    bool open = false;
    for (uint32_t i = 0; i < n; ++i) {
      if (i + kAhead < n) d.Contents(mesh[i + kAhead]);
      if (!open) d.BeginPass(0), open = true;
      d.DrawApart(mesh[i]);
      if (passes > 1) {
        d.EndPass(), d.BeginPass(1);
        d.DrawApart(mesh[i]);
        d.EndPass(), open = false;
      }
    }
    if (open) d.EndPass();
    d.End();
  }

  place(kIdentity);
  ctx.r3.u64 = global(base, kMatrices), ctx.r4.u64 = kIdentity, ctx.r5.u64 = 1;
  sub_820FD520(ctx, base);
  if (const uint32_t n = meshes.count[1]; n != 0) {
    const uint32_t* const mesh = meshes.mesh[1];
    for (uint32_t i = 0; i < n && i < kAhead; ++i) d.Contents(mesh[i]);
    d.Begin(1);
    d.BeginPass(0);
    for (uint32_t i = 0; i < n; ++i) {
      if (i + kAhead < n) d.Contents(mesh[i + kAhead]);
      d.Draw(mesh[i]);
    }
    d.EndPass();
    d.End();
  }
  ctx.r1.u64 = caller;
  return true;
}

}  // namespace tt::native
