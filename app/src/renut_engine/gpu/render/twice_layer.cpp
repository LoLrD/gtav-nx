#include "renut_engine/gpu/render/twice_layer.h"

#include "renut_engine/gpu/backend/backend.h"
#include "renut_engine/gpu/backend/gpu_profile.h"
#include "renut_engine/gpu/backend/video.h"
#include "renut_engine/gpu/backend/video_internal.h"
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/render/draw.h"
#include "renut_engine/gpu/render/surfaces.h"
#include "renut_engine/gpu/render/textures.h"

#include "host_shaders/twice_layer_ps.spirv.h"
#if defined(PLUME_DEKO3D)
#include "host_shaders/twice_layer_ps.deko3d.h"
#endif
#if defined(_WIN32)
#include "host_shaders/twice_layer_ps.dxil.h"
#endif

#include <atomic>
#include <memory>
#include <utility>

namespace renut::gpu {
namespace {

struct Layer {
  DepthImage image;
  HostSurface *target = nullptr;
  std::unique_ptr<plume::RenderShader> shader;
  std::unique_ptr<plume::RenderPipeline> pipeline;
  plume::RenderFormat format = plume::RenderFormat::UNKNOWN;
};
Layer g_layer;
std::atomic<bool> g_works{true};

plume::RenderBlendDesc Over() {
  plume::RenderBlendDesc blend = plume::RenderBlendDesc::AlphaBlend();
  blend.srcBlend = plume::RenderBlend::ONE;
  return blend;
}

bool MakePipeline(VideoState &s, plume::RenderFormat format) {
  if (g_layer.pipeline) return g_layer.format == format;
  if (!g_layer.shader)
    g_layer.shader = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(twice_layer_ps), "twice_layer_ps");
  if (!g_layer.shader || !s.present_vs) return false;
  plume::RenderGraphicsPipelineDesc desc;
  desc.pipelineLayout = s.utility_layout.get();
  desc.vertexShader = s.present_vs.get();
  desc.pixelShader = g_layer.shader.get();
  desc.primitiveTopology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
  desc.cullMode = plume::RenderCullMode::NONE;
  desc.renderTargetCount = 1;
  desc.renderTargetFormat[0] = format;
  desc.renderTargetBlend[0] = Over();
  desc.depthTargetFormat = plume::RenderFormat::UNKNOWN;
  g_layer.pipeline = s.device->createGraphicsPipeline(desc);
  g_layer.format = format;
  if (g_layer.pipeline) g_layer.pipeline->setName("renut twice layer");
  return g_layer.pipeline != nullptr;
}

bool MakeImage(const HostSurface &target) {
  DepthImage &image = g_layer.image;
  if (image.texture && image.host_width == target.scale.Size(target.width) &&
      image.host_height == target.scale.Size(target.height) && image.format == target.format)
    return true;
  if (image.texture) RetireDepthImageLocked(image);
  image = {};
  return MakeDepthImageLocked(target, image);
}

bool Bind(VideoState &s, HostSurface *target) {
  TransitionSurfaceLocked(target, plume::RenderTextureLayout::COLOR_WRITE);
  plume::RenderFramebuffer *framebuffer = GetFramebufferLocked(&target, 1, nullptr);
  if (framebuffer) s.command_list->setFramebuffer(framebuffer);
  return framebuffer != nullptr;
}

bool Begin(VideoState &s, HostSurface *target) {
  if (!target || target->depth || target->samples != plume::RenderSampleCount::COUNT_1 ||
      !Video::EnsureCommandListLocked() || !MakePipeline(s, target->format) || !MakeImage(*target))
    return false;
  DepthHandOverBeforeRetireLocked(target);
  SwapDepthImageLocked(*target, g_layer.image);
  g_layer.target = target;
  if (Bind(s, target)) s.command_list->clearColor(0, plume::RenderColor(0.0f, 0.0f, 0.0f, 0.0f));
  ForgetBoundGraphicsStateLocked();
  return true;
}

}  // namespace

bool TwiceLayerWorks() { return g_works.load(std::memory_order_relaxed); }

void TwiceLayerBeginLocked(u32 surface_va) {
  if (Begin(State(), GetHostSurfaceLocked(surface_va))) return;
  g_works.store(false, std::memory_order_relaxed);
  RGPU_WARN("[renut] no layer for the target {:08X}: what goes into it is drawn twice, as in the game", surface_va);
}

void TwiceLayerEndLocked() {
  HostSurface *target = std::exchange(g_layer.target, nullptr);
  if (!target) return;
  VideoState &s = State();
  const uint32_t slot = SurfaceSampleSlotLocked(target);
  TransitionSurfaceLocked(target, plume::RenderTextureLayout::SHADER_READ);
  SwapDepthImageLocked(*target, g_layer.image);
  static const uint32_t label = gpu_profile::Label("twice layer");
  gpu_profile::Mark(s, label);
  if (slot != kInvalidDescriptor && Bind(s, target)) {
    plume::RenderCommandList *cmd = s.command_list;
    const uint32_t width = target->scale.Size(target->width), height = target->scale.Size(target->height);
    cmd->setViewports(plume::RenderViewport(0.0f, 0.0f, float(width), float(height)));
    cmd->setScissors(plume::RenderRect(0, 0, int32_t(width), int32_t(height)));
    cmd->setGraphicsPipelineLayout(s.utility_layout.get());
    cmd->setPipeline(g_layer.pipeline.get());
    cmd->setGraphicsDescriptorSet(s.texture_set.get(), 0);
    cmd->setGraphicsDescriptorSet(s.sampler_set.get(), 1);
    UtilityPush push{};
    push.scale[0] = push.scale[1] = 1.0f;
    push.texture_index = slot;
    push.sampler_index = kPointClampSamplerSlot;
    cmd->setGraphicsPushConstants(0, &push, 0, sizeof(push));
    cmd->drawInstanced(3, 1, 0, 0);
    ++target->writes;
  }
  ForgetBoundGraphicsStateLocked();
}

void TwiceLayerForgetTargetLocked(const HostSurface *surface) {
  if (surface != g_layer.target || !surface) return;
  g_layer.target = nullptr;
  RetireDepthImageLocked(g_layer.image);
  g_layer.image = {};
}

}  // namespace renut::gpu
