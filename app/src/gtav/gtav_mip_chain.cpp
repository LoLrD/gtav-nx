#include "renut_engine/gpu/d3d/d3d.h"
#include "renut_engine/gpu/d3d/d3d_native.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/ppc.h>

#include <fmt/format.h>

#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string>
#include <unordered_map>

#if !REX_PLATFORM_SWITCH
#include <execinfo.h>
#endif

REXCVAR_DEFINE_BOOL(gtav_mip_chain_slot0, false, "GTAV",
                    "The game's mip chain builder (a render target's vtable +116) draws every level of the target into "
                    "the render target slot it is given and empties the other slots, RT0 among them. The renderer binds "
                    "targets from RT0 on, so a chain into slot 1-3 drew nothing (\"no targets\") and its resolves copied "
                    "the target's undrawn image into the levels. On: such a chain binds its target in slot 0 and runs "
                    "for slot 0: the same surface, the same draws and resolves, the device left as the game leaves it. "
                    "Off: as the game calls it. Applied on the fly");
REXCVAR_DEFINE_BOOL(gtav_diag_mip_targets, false, "GTAV",
                    "Diagnostics: the game's mip chain builder and its texture blit (both draw rage_fastmipmap and "
                    "resolve) counted by the render target slot they draw into; a call whose slot holds no surface, or "
                    "a later slot with RT0 empty, is logged with the texture and the host stack (\"[mip-diag]\")")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace {

namespace native = renut::gpu::native;
namespace d3d = renut::gpu::d3d;

constexpr uint32_t kDeviceGlobal = 0x83D71C8C;
constexpr uint32_t kScreenSize = 0x83997AE4;
constexpr uint32_t kScreenSizeTls = 0x83D73AA4;
constexpr uint32_t kLogged = 64;

uint32_t Load32(const uint8_t* base, uint32_t a) {
  const uint8_t* p = base + a;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

uint32_t Load16(const uint8_t* base, uint32_t a) {
  const uint8_t* p = base + a;
  return uint32_t(p[0]) << 8 | p[1];
}

std::string Stack() {
#if REX_PLATFORM_SWITCH
  return {};
#else
  void* frames[16];
  const int n = backtrace(frames, 16);
  char** names = backtrace_symbols(frames, n);
  std::string out;
  for (int i = 2; i < n; ++i) {
    std::string line = names[i];
    const size_t at = line.find(" 0x");
    const size_t symbol = at == std::string::npos ? std::string::npos : line.find(' ', at + 3);
    std::string name = symbol == std::string::npos ? line : line.substr(symbol + 1);
    const size_t plus = name.find(" + ");
    out += " < " + (plus == std::string::npos ? name : name.substr(0, plus));
  }
  free(names);
  return out;
#endif
}

struct Totals {
  uint64_t calls = 0, empty_slot = 0, empty_all = 0, beside_empty_rt0 = 0, moved = 0;
  uint64_t by_slot[5] = {};
};

std::mutex g_mutex;
Totals g_chain, g_blit;
std::unordered_map<std::string, uint64_t> g_stacks;
uint32_t g_logged = 0;
std::chrono::steady_clock::time_point g_last = std::chrono::steady_clock::now();

void Report() {
  const auto now = std::chrono::steady_clock::now();
  if (now - g_last < std::chrono::seconds(10))
    return;
  g_last = now;
  REXLOG_INFO("[mip-diag] 10 s: chain {} calls (slots {}/{}/{}/{}/{}; {} with an empty slot, {} with no target or depth, "
              "{} into a later slot with RT0 empty, {} moved to slot 0), blit {} calls ({} with an empty slot, {} with "
              "no target or depth)",
              g_chain.calls, g_chain.by_slot[0], g_chain.by_slot[1], g_chain.by_slot[2], g_chain.by_slot[3],
              g_chain.by_slot[4], g_chain.empty_slot, g_chain.empty_all, g_chain.beside_empty_rt0, g_chain.moved,
              g_blit.calls, g_blit.empty_slot, g_blit.empty_all);
  g_chain = {};
  g_blit = {};
}

std::string Viewport(native::Device d) {
  std::string out;
  for (uint32_t i = 0; i < 6; ++i)
    out += fmt::format(" {:.3f}", d.F(d3d::kDeviceOffsetViewport + i * 4));
  for (uint32_t i = 0; i < 4; ++i)
    out += fmt::format(" {}", int32_t(d.W(native::off::ScissorRect + i * 4)));
  return out;
}

void Note(const char* what, Totals& totals, uint8_t* base, uint32_t texture, uint32_t slot, bool moved) {
  const native::Device d = native::DeviceAt(Load32(base, kDeviceGlobal));
  uint32_t rt[4];
  for (uint32_t i = 0; i < 4; ++i)
    rt[i] = d.W(native::off::RenderTargets + i * 4);
  const uint32_t depth = d.W(native::off::DepthStencil);
  const bool empty_slot = slot >= 4 || !rt[slot];
  const bool empty_all = !rt[0] && !rt[1] && !rt[2] && !rt[3] && !depth;
  const bool beside_empty_rt0 = slot > 0 && slot < 4 && rt[slot] && !rt[0];
  std::lock_guard lock(g_mutex);
  ++totals.calls;
  ++totals.by_slot[slot < 4 ? slot : 4];
  totals.empty_slot += empty_slot;
  totals.empty_all += empty_all;
  totals.beside_empty_rt0 += beside_empty_rt0;
  totals.moved += moved;
  if (empty_slot || (slot > 0 && slot < 4)) {
    const uint32_t d3d_texture = Load32(base, texture + 88);
    std::string stack = fmt::format("{} slot {}{}", what, slot, Stack());
    const uint64_t seen = g_stacks[stack]++;
    if (!seen || ((seen & (seen - 1)) == 0 && g_logged < kLogged * 4)) {
      ++g_logged;
      REXLOG_WARN("[mip-diag] {} into {} slot {} (x{}): texture {:08X} {}x{} kind {} surface {:08X} d3d {:08X} "
                  "(dword 5 {:08X}); targets {:08X} {:08X} {:08X} {:08X} depth {:08X}; viewport{};{}",
                  what, empty_slot ? "an empty" : "a set", slot, seen + 1, texture, Load16(base, texture + 64),
                  Load16(base, texture + 66), Load32(base, texture + 52), Load32(base, texture + 76), d3d_texture,
                  d3d_texture ? Load32(base, d3d_texture + 0x1C + 20) : 0, rt[0], rt[1], rt[2], rt[3], depth,
                  Viewport(d), stack.substr(stack.find(" < ") == std::string::npos ? stack.size() : stack.find(" < ")));
    }
  }
  Report();
}

bool DiagOn() {
  static const bool on = REXCVAR_GET(gtav_diag_mip_targets);
  return on;
}

void TakeDrawLog() {
  static std::atomic<uint32_t> takes{0};
  static std::atomic<int64_t> last{0};
  const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
                          std::chrono::steady_clock::now().time_since_epoch())
                          .count();
  if (takes.load(std::memory_order_relaxed) >= 3 || now - last.load(std::memory_order_relaxed) < 5)
    return;
  last.store(now, std::memory_order_relaxed);
  const uint32_t take = 100 + takes.fetch_add(1, std::memory_order_relaxed);
  rex::cvar::SetFlagByName("banjo_renut_diag_draw_log_take", std::to_string(take));
  REXLOG_INFO("[mip-diag] draw log take {} at a chain", take);
}

bool LargerThanScreen(const PPCContext& ctx, const uint8_t* base, uint32_t texture) {
  const uint32_t screen = Load32(base, Load32(base, ctx.r13.u32) + 236) ? kScreenSizeTls : kScreenSize;
  return int32_t(Load16(base, texture + 64)) > int32_t(Load32(base, screen)) ||
         int32_t(Load16(base, texture + 66)) > int32_t(Load32(base, screen + 4));
}

struct Window {
  float viewport[6];
  int32_t scissor[4];
};

Window WindowOf(native::Device d) {
  Window w;
  for (uint32_t i = 0; i < 6; ++i)
    w.viewport[i] = d.F(d3d::kDeviceOffsetViewport + i * 4);
  for (uint32_t i = 0; i < 4; ++i)
    w.scissor[i] = int32_t(d.W(native::off::ScissorRect + i * 4));
  return w;
}

void SetWindow(native::Device d, const Window& w) {
  native::SetViewport(d, w.viewport[0], w.viewport[1], w.viewport[2], w.viewport[3], w.viewport[4], w.viewport[5]);
  native::SetScissorRect(d, w.scissor[0], w.scissor[1], w.scissor[2], w.scissor[3]);
}

}  // namespace

namespace renut::gpu {
void NoteSurfaceHeader(uint32_t surface_va);
}

REX_EXTERN(__imp__sub_832EBCC8);

namespace {

constexpr uint32_t kMipEffect = 0x83D73FA0;
constexpr uint32_t kBlendRequested = 0x83D72598;
constexpr uint32_t kBlendApplied = 0x83D72768;
constexpr uint32_t kStatesPending = 0x83D7254E;
constexpr uint32_t kFlipOff = 0x83D72778;
constexpr uint32_t kFlipOn = 0x83D7277C;
constexpr uint32_t kFlipBuild = 0x83993F10;
constexpr uint32_t kFlipBuildValue = 0x1A220197;
constexpr uint32_t kColorWriteEnable = 0x3004;

void GameSetRenderTarget(const uint8_t* base, uint32_t index, uint32_t surface) {
  native::Device d = native::DeviceAt(Load32(base, kDeviceGlobal));
  renut::gpu::NoteSurfaceHeader(surface);
  native::SetRenderTarget(d, index, surface);
  uint32_t window[4];
  for (uint32_t i = 0; i < 4; ++i)
    window[i] = uint32_t(native::TruncateToI64(d.F(d3d::kDeviceOffsetViewport + i * 4)));
  float min_z = d.F(d3d::kDeviceOffsetViewport + 16);
  float max_z = d.F(d3d::kDeviceOffsetViewport + 20);
  if (!Load32(base, kFlipOff) && base[kFlipOn] && Load32(base, kFlipBuild) == kFlipBuildValue) {
    min_z = 1.0f - min_z;
    max_z = 1.0f - max_z;
  }
  native::SetViewport(d, float(double(window[0])), float(double(window[1])), float(double(window[2])),
                      float(double(window[3])), min_z, max_z);
}

std::string StateDigest(const uint8_t* base, native::Device d) {
  std::string out = fmt::format("targets {:08X} {:08X} {:08X} {:08X} depth {:08X}; mask {:04X} write", d.W(native::off::RenderTargets),
                                d.W(native::off::RenderTargets + 4), d.W(native::off::RenderTargets + 8),
                                d.W(native::off::RenderTargets + 12), d.W(native::off::DepthStencil),
                                d.W(native::off::ColorMask) & 0xFFFF);
  for (uint32_t i = 0; i < 4; ++i)
    out += fmt::format(" {:X}", d.W(kColorWriteEnable + i * 4));
  out += fmt::format("; info {:08X} {:08X} {:08X} {:08X} {:08X} msaa {:X} flags3 {:02X}; blend {:08X} {:08X} {:08X} {:08X};"
                     " rage blend {:08X} applied {:08X} pending {:02X}; window",
                     d.W(native::off::SurfaceInfo), d.W(native::off::Color0Info), d.W(native::off::Color0Info + 8),
                     d.W(native::off::Color0Info + 12), d.W(native::off::Color0Info + 16), d.W(0x29BC),
                     d.B(native::off::Flags3), d.W(native::off::BlendControl0), d.W(native::off::BlendControl1),
                     d.W(native::off::BlendControl2), d.W(native::off::BlendControl3), Load32(base, kBlendRequested),
                     Load32(base, kBlendApplied), base[kStatesPending]);
  return out + Viewport(d);
}

}  // namespace

REX_HOOK_RAW(sub_832EBCC8) {
  const uint32_t slot = ctx.r5.u32;
  native::Device d = native::DeviceAt(Load32(base, kDeviceGlobal));
  const uint32_t target = slot > 0 && slot < 4 ? d.W(native::off::RenderTargets + slot * 4) : 0;
  const bool move = target && REXCVAR_GET(gtav_mip_chain_slot0) && !LargerThanScreen(ctx, base, ctx.r3.u32);
  static std::atomic<uint32_t> states_logged{0};
  const bool log_state = DiagOn() && slot > 0 && states_logged.fetch_add(1, std::memory_order_relaxed) < 48;
  const std::string state_before = log_state ? StateDigest(base, d) : std::string();
  if (DiagOn()) {
    Note("chain", g_chain, base, ctx.r3.u32, slot, move);
    TakeDrawLog();
  }
  if (!move) {
    __imp__sub_832EBCC8(ctx, base);
    if (log_state)
      REXLOG_INFO("[mip-diag] chain into slot {} as the game calls it: before {}; after {}", slot, state_before,
                  StateDigest(base, native::DeviceAt(Load32(base, kDeviceGlobal))));
    return;
  }
  uint32_t targets[4];
  for (uint32_t i = 0; i < 4; ++i)
    targets[i] = d.W(native::off::RenderTargets + i * 4);
  const bool depth = d.W(native::off::DepthStencil) != 0;
  const uint32_t surface_info = d.W(native::off::SurfaceInfo);
  const uint32_t surface_msaa = d.W(0x29BC);
  const uint32_t color0_info = d.W(native::off::Color0Info);
  const Window entry = WindowOf(d);
  native::SetRenderTarget(d, 0, target);
  if (!depth)
    SetWindow(d, entry);
  const PPCContext saved = ctx;
  ctx.r5.u64 = 0;
  __imp__sub_832EBCC8(ctx, base);
  ctx = saved;
  if (targets[0]) {
    GameSetRenderTarget(base, 0, targets[0]);
    for (uint32_t i = 1; i < 4; ++i)
      if (i != slot && targets[i])
        GameSetRenderTarget(base, i, targets[i]);
  } else {
    d = native::DeviceAt(Load32(base, kDeviceGlobal));
    const Window after = WindowOf(d);
    native::SetRenderTarget(d, 0, 0);
    SetWindow(d, after);
    if (!depth) {
      d.SetW(native::off::SurfaceInfo, surface_info);
      d.SetW(0x29BC, surface_msaa);
    }
    d.SetW(native::off::Color0Info, color0_info);
    GameSetRenderTarget(base, slot, target);
  }
  if (log_state)
    REXLOG_INFO("[mip-diag] chain into slot {} moved to slot 0: before {}; after {}", slot, state_before,
                StateDigest(base, native::DeviceAt(Load32(base, kDeviceGlobal))));
}

REX_EXTERN(__imp__sub_832E9B10);
REX_HOOK_RAW(sub_832E9B10) {
  if (DiagOn())
    Note("blit", g_blit, base, ctx.r3.u32, 0, false);
  __imp__sub_832E9B10(ctx, base);
}
