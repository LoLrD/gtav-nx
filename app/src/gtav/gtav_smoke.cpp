#include "gtav_script_call.h"

#include "../renut_engine/gpu/d3d/d3d_native.h"

#include <rex/cvar.h>
#include <rex/hook.h>

#include <cstdint>

REXCVAR_DEFINE_BOOL(gtav_smoke_skip_clear, true, "GTAV",
                    "Smoke that covers nothing of a pixel leaves before its lighting. The same picture. false: lit first, as in "
                    "the game");
REX_EXTERN(__imp__sub_826C3258);
REX_EXTERN(__imp__sub_826E7B78);

namespace gtav {
namespace {

constexpr uint32_t kDevice = 0x83D71C8Cu, kRegister = 60;
constexpr float kCoversNothing = 1e-30f;

bool g_particles = false;

void SetShader(uint8_t* base, bool skip_clear) {
  auto& device = *reinterpret_cast<renut::gpu::d3d::Device*>(base + script::Load32(base, kDevice));
  auto& constant = device.m_Constants.PixelShaderF[kRegister];
  constant[0] = 0.0f;
  constant[1] = skip_clear ? kCoversNothing : 0.0f;
  constant[2] = 0.0f;
  constant[3] = 0.0f;
  device.m_Pending[1] = uint64_t(device.m_Pending[1]) | uint64_t(1) << (63 - kRegister / 4);
}

}  // namespace
}  // namespace gtav

REX_HOOK_RAW(sub_826E7B78) {
  __imp__sub_826E7B78(ctx, base);
  gtav::g_particles = true;
  gtav::SetShader(base, REXCVAR_GET(gtav_smoke_skip_clear));
}

REX_HOOK_RAW(sub_826C3258) {
  if (gtav::g_particles) gtav::SetShader(base, false);
  gtav::g_particles = false;
  __imp__sub_826C3258(ctx, base);
}
