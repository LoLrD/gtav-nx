#include "gtav_script_call.h"

#include "../renut_engine/gpu/backend/render_thread.h"
#include "../renut_engine/gpu/d3d/d3d_native.h"
#include "../renut_engine/gpu/render/twice_layer.h"

#include <rex/cvar.h>
#include <rex/hook.h>

#include <cstdint>
#include <utility>

REXCVAR_DEFINE_BOOL(gtav_smoke_list_once, true, "GTAV",
                    "Every frame the game draws its list of high quality particles (most of the smoke) twice in a row. true: "
                    "once, into a layer of its own, laid over the picture as the two would have been. false: as in the game");
REXCVAR_DEFINE_BOOL(gtav_smoke_skip_clear, true, "GTAV",
                    "Smoke that covers nothing of a pixel leaves before its lighting. The same picture. false: lit first, as in "
                    "the game");

REX_EXTERN(__imp__sub_826C3258);
REX_EXTERN(__imp__sub_826E7B78);
REX_EXTERN(__imp__sub_82EF89A8);
REX_EXTERN(__imp__sub_831A19C0);

namespace gtav {
namespace {

using script::Load32;
using script::Store32;

constexpr uint32_t kManager = 0x83BF0DF0u, kMiddleList = 4136, kHighList = 4140;
constexpr uint32_t kParticles = 0x83B275E8u, kSecondView = 480;
constexpr uint32_t kThreader = 0x83C81C3Cu, kDrawnBuffer = 2;
constexpr uint32_t kCount = 5;
constexpr uint32_t kDevice = 0x83D71C8Cu, kRegister = 60;
constexpr uint32_t kEffectsWorthLayer = 4;
constexpr float kCoversNothing = 1e-30f;

struct Frame {
  bool started = false;
  bool once = false;
  bool layer = false;
  uint32_t held = 0;
  uint32_t value = 0;
};
Frame g_frame;

uint32_t DrawnBuffer(const uint8_t* base) { return base[Load32(base, kThreader) + kDrawnBuffer]; }

uint32_t Effects(const uint8_t* base, uint32_t list) {
  return Load32(base, Load32(base, kManager + list) + 4 * (DrawnBuffer(base) + kCount));
}

void Hold(uint8_t* base, uint32_t address) {
  g_frame.held = address;
  g_frame.value = Load32(base, address);
  Store32(base, address, 0);
}

void Release(uint8_t* base) {
  if (g_frame.held) Store32(base, g_frame.held, g_frame.value);
  g_frame.held = 0;
}

void OpenLayer(const uint8_t* base) {
  const uint32_t target = Load32(base, Load32(base, kDevice) + renut::gpu::d3d::kDeviceOffsetRenderTargets);
  renut::gpu::render_thread::Queue([target] { renut::gpu::TwiceLayerBeginLocked(target); });
  g_frame.layer = true;
}

void CloseLayer() {
  if (std::exchange(g_frame.layer, false)) renut::gpu::render_thread::Queue([] { renut::gpu::TwiceLayerEndLocked(); });
}

void SetShader(uint8_t* base, bool layer, bool skip_clear) {
  auto& device = *reinterpret_cast<renut::gpu::d3d::Device*>(base + Load32(base, kDevice));
  auto& constant = device.m_Constants.PixelShaderF[kRegister];
  constant[0] = layer ? 1.0f : 0.0f;
  constant[1] = skip_clear ? kCoversNothing : 0.0f;
  constant[2] = 0.0f;
  constant[3] = 0.0f;
  device.m_Pending[1] = uint64_t(device.m_Pending[1]) | uint64_t(1) << (63 - kRegister / 4);
}

void Begin(uint8_t* base) {
  g_frame.started = true;
  g_frame.once = REXCVAR_GET(gtav_smoke_list_once) && renut::gpu::TwiceLayerWorks() &&
                 Effects(base, kHighList) >= kEffectsWorthLayer && !Effects(base, kMiddleList) &&
                 !base[Load32(base, kParticles) + kSecondView + DrawnBuffer(base)];
}

void BeforeList(uint8_t* base, uint32_t list) {
  CloseLayer();
  const bool twice = g_frame.once && list == Load32(base, kManager + kHighList);
  if (twice) {
    OpenLayer(base);
    Hold(base, list + 4 * (DrawnBuffer(base) + kCount));
  }
  SetShader(base, twice, REXCVAR_GET(gtav_smoke_skip_clear));
}

void End(uint8_t* base) {
  CloseLayer();
  Release(base);
  g_frame = {};
  SetShader(base, false, false);
}

}  // namespace
}  // namespace gtav

REX_HOOK_RAW(sub_826E7B78) {
  __imp__sub_826E7B78(ctx, base);
  gtav::Begin(base);
}

REX_HOOK_RAW(sub_831A19C0) {
  const uint32_t list = ctx.r4.u32;
  __imp__sub_831A19C0(ctx, base);
  gtav::BeforeList(base, list);
}

REX_HOOK_RAW(sub_82EF89A8) {
  __imp__sub_82EF89A8(ctx, base);
  gtav::CloseLayer();
}

REX_HOOK_RAW(sub_826C3258) {
  if (gtav::g_frame.started) gtav::End(base);
  __imp__sub_826C3258(ctx, base);
}
