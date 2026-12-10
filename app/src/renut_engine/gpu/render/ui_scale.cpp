// banjo-nx (2026-10-21, internal resolution, the user's request: 648p handheld, 900p docked, the HUD at the display's
// resolution; sa2-nx and Peggle 2 switch their resolution by the console's mode too).
//
// An emulator trace of a gameplay frame: the 3D scene into a 1280x720 target, depth of field into a second one, the bloom
// chain, the final composite (pixel shader 981A6A58F2ABFA42) into that second target, then the HUD over it (alpha-blended
// quads without the depth or stencil test) and its resolve to the front buffer. Every target of the frame is drawn at the
// internal resolution (surfaces.cpp, LatchResolutionScaleLocked; the post-processing buffers and shadow maps keep the
// console's sizes); right after the composite and SMAA (render/smaa.cpp) one full-screen pass scales the composite's
// target into its UI target at the display's resolution (shaders/host/ui_upscale_ps.hlsl: bilinear, one sample a pixel,
// the user's choice in every config; ui_upscale_bicubic_ps.hlsl with banjo_renut_upscale_filter 1), and the rest of the
// frame's lookups of that target answer the UI target
// (RedirectToUiSurfaceLocked): the HUD, its clears and the resolve to the front buffer, which the present shows as it is.
// Recorded like render/smaa.cpp: the utility layout, its bindless tables and push block.
#include "renut_engine/gpu/render/ui_scale.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>

#include <plume_render_interface.h>

#include "renut_engine/gpu/backend/backend.h"
#include "renut_engine/gpu/backend/gpu_profile.h"
#include "renut_engine/gpu/backend/video.h"
#include "renut_engine/gpu/banjo_renut_tuning.h"
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/render/surfaces.h"

#include "host_shaders/smaa_vs.spirv.h"
#include "host_shaders/ui_depth_upscale_ps.spirv.h"
#include "host_shaders/ui_upscale_bicubic_ps.spirv.h"
#include "host_shaders/ui_upscale_easu_ps.spirv.h"
#include "host_shaders/ui_upscale_ps.spirv.h"
#include "host_shaders/ui_upscale_rcas_ps.spirv.h"
#if defined(PLUME_DEKO3D)
#include "host_shaders/smaa_vs.deko3d.h"
#include "host_shaders/ui_depth_upscale_ps.deko3d.h"
#include "host_shaders/ui_upscale_bicubic_ps.deko3d.h"
#include "host_shaders/ui_upscale_easu_ps.deko3d.h"
#include "host_shaders/ui_upscale_ps.deko3d.h"
#include "host_shaders/ui_upscale_rcas_ps.deko3d.h"
#endif
#if defined(_WIN32)
#include "host_shaders/smaa_vs.dxil.h"
#include "host_shaders/ui_depth_upscale_ps.dxil.h"
#include "host_shaders/ui_upscale_bicubic_ps.dxil.h"
#include "host_shaders/ui_upscale_easu_ps.dxil.h"
#include "host_shaders/ui_upscale_ps.dxil.h"
#include "host_shaders/ui_upscale_rcas_ps.dxil.h"
#endif

namespace renut::gpu {
// render/draw.cpp (banjo-nx 2026-11-24): a resolve left in the target's image, settled as at a whole clear.
void HandOverBeforeWholeWriteLocked(HostSurface *surface);
namespace {

enum UpscaleShader : uint32_t { kBilinear, kBicubic, kEasu, kRcas, kUpscaleShaders };

struct SharpenTarget {
  std::unique_ptr<plume::RenderTexture> texture;
  std::unique_ptr<plume::RenderTextureView> view;
  std::unique_ptr<plume::RenderFramebuffer> framebuffer;
  uint32_t slot = kInvalidDescriptor;
  uint32_t width = 0, height = 0;
  plume::RenderFormat format = plume::RenderFormat::UNKNOWN;
  plume::RenderTextureLayout layout = plume::RenderTextureLayout::UNKNOWN;

  void Release() {
    if (slot != kInvalidDescriptor)
      Video::FreeTextureSlotLocked(slot);
    slot = kInvalidDescriptor;
    Video::RetireLocked(std::move(framebuffer));
    Video::RetireLocked(std::move(view));
    Video::RetireLocked(std::move(texture));
    width = height = 0;
    format = plume::RenderFormat::UNKNOWN;
    layout = plume::RenderTextureLayout::UNKNOWN;
  }
};

struct UiScalePass {
  bool failed = false;  // a shader could not be made: the HUD stays at the internal resolution
  std::unique_ptr<plume::RenderShader> vs, ps[kUpscaleShaders];
  SharpenTarget sharpen;
  std::unordered_map<uint32_t, std::unique_ptr<plume::RenderPipeline>> pipelines;  // by the target's format and filter
  // The UI target's framebuffer, for the surface and generation it was made for.
  const HostSurface *target = nullptr;
  uint64_t target_generation = 0;
  std::unique_ptr<plume::RenderFramebuffer> framebuffer;
  // The depth pass (UiDepthAfterCompositeLocked): its shader, pipelines by the depth format, framebuffer.
  std::unique_ptr<plume::RenderShader> depth_ps;
  std::unordered_map<uint32_t, std::unique_ptr<plume::RenderPipeline>> depth_pipelines;
  const HostSurface *depth_target = nullptr;
  uint64_t depth_generation = 0;
  std::unique_ptr<plume::RenderFramebuffer> depth_framebuffer;
  bool depth_failed = false;
};
UiScalePass g_pass;

plume::RenderPipeline *Pipeline(VideoState &s, plume::RenderFormat format, uint32_t filter) {
  UiScalePass &p = g_pass;
  if (!p.ps[kBilinear]) {
    if (!p.vs)
      p.vs = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(smaa_vs), "smaa_vs");
    p.ps[kBilinear] = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_upscale_ps), "ui_upscale_ps");
    p.ps[kBicubic] = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_upscale_bicubic_ps), "ui_upscale_bicubic_ps");
    p.ps[kEasu] = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_upscale_easu_ps), "ui_upscale_easu_ps");
    p.ps[kRcas] = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_upscale_rcas_ps), "ui_upscale_rcas_ps");
    if (!p.vs || !p.ps[kBilinear] || !p.ps[kBicubic] || !p.ps[kEasu] || !p.ps[kRcas]) {
      p.failed = true;
      RGPU_WARN("[renut] the upscale's shaders could not be made: the HUD stays at the internal resolution");
      return nullptr;
    }
  }
  auto &pipeline = p.pipelines[uint32_t(format) << 2 | filter];
  if (!pipeline) {
    plume::RenderGraphicsPipelineDesc desc;
    desc.pipelineLayout = s.utility_layout.get();
    desc.vertexShader = p.vs.get();
    desc.pixelShader = p.ps[filter].get();
    desc.primitiveTopology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
    desc.cullMode = plume::RenderCullMode::NONE;
    desc.renderTargetCount = 1;
    desc.renderTargetFormat[0] = format;
    desc.renderTargetBlend[0] = plume::RenderBlendDesc::Copy();
    desc.depthTargetFormat = plume::RenderFormat::UNKNOWN;
    pipeline = s.device->createGraphicsPipeline(desc);
    if (!pipeline) {
      p.failed = true;
      RGPU_WARN("[renut] the upscale's pipeline could not be made: the HUD stays at the internal resolution");
      return nullptr;
    }
    pipeline->setName("renut UI upscale");
  }
  return pipeline.get();
}

plume::RenderPipeline *DepthPipeline(VideoState &s, plume::RenderFormat format) {
  UiScalePass &p = g_pass;
  if (!p.depth_ps) {
    if (!p.vs)
      p.vs = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(smaa_vs), "smaa_vs");
    p.depth_ps = CreateHostShader(s.device.get(), RENUT_HOST_SHADER(ui_depth_upscale_ps), "ui_depth_upscale_ps");
    if (!p.vs || !p.depth_ps) {
      p.depth_failed = true;
      RGPU_WARN("[renut] the UI depth pass's shaders could not be made");
      return nullptr;
    }
  }
  auto &pipeline = p.depth_pipelines[uint32_t(format)];
  if (!pipeline) {
    plume::RenderGraphicsPipelineDesc desc;
    desc.pipelineLayout = s.utility_layout.get();
    desc.vertexShader = p.vs.get();
    desc.pixelShader = p.depth_ps.get();
    desc.primitiveTopology = plume::RenderPrimitiveTopology::TRIANGLE_LIST;
    desc.cullMode = plume::RenderCullMode::NONE;
    desc.renderTargetCount = 0;
    desc.depthTargetFormat = format;
    desc.depthEnabled = true;
    desc.depthWriteEnabled = true;
    desc.depthFunction = plume::RenderComparisonFunction::ALWAYS;
    pipeline = s.device->createGraphicsPipeline(desc);
    if (!pipeline) {
      p.depth_failed = true;
      RGPU_WARN("[renut] the UI depth pass's pipeline could not be made");
      return nullptr;
    }
    pipeline->setName("renut UI depth upscale");
  }
  return pipeline.get();
}

bool MakeSharpenTarget(VideoState &s, SharpenTarget &t, uint32_t width, uint32_t height, plume::RenderFormat format) {
  if (t.framebuffer && t.width == width && t.height == height && t.format == format)
    return true;
  t.Release();
  t.texture = s.device->createTexture(plume::RenderTextureDesc::ColorTarget(width, height, format));
  if (t.texture) {
    t.texture->setName("renut UI upscale sharpen");
    t.view = t.texture->createTextureView(plume::RenderTextureViewDesc::Texture2D(format));
  }
  if (t.view)
    t.slot = Video::AllocateTextureSlotLocked();
  if (t.slot != kInvalidDescriptor) {
    Video::SetTextureSlotLocked(t.slot, t.texture.get(), t.view.get());
    const plume::RenderTexture *colors[1] = {t.texture.get()};
    t.framebuffer = s.device->createFramebuffer(plume::RenderFramebufferDesc(colors, 1, nullptr));
  }
  if (!t.framebuffer) {
    t.Release();
    static uint32_t logged = 0;
    if (logged++ < 16)
      RGPU_WARN("[renut] the upscale's sharpening target could not be made ({}x{}): FSR 1 without RCAS this frame",
                width, height);
    return false;
  }
  t.width = width;
  t.height = height;
  t.format = format;
  return true;
}

}  // namespace

// ssasr-nx (2026-12-01, ssasr_ui_depth_partial; A/B 319): the pass, in parts. 'begin': the frame's first (the UI target's
// stencil cleared, the rest of the frame's lookups redirected to it). 'rects' / 'rect_count': the parts of the UI target
// (host pixels) to fill from the scene's depth; rects null: all of it. Each pixel is the same nearest texel whichever
// part writes it.
HostSurface *UiDepthPassLocked(HostSurface *depth, bool begin, const plume::RenderRect *rects, uint32_t rect_count);

HostSurface *UiDepthAfterCompositeLocked(HostSurface *depth) {
  return UiDepthPassLocked(depth, true, nullptr, 0);
}

// ssasr-nx (2026-12-01, ssasr_cascade_layers): the same pass one to one: 'fb' (a depth target of 'depth_format', w x h)
// takes the float texture in 'source_slot' (the same size) as its depth, texel for texel.
bool UiDepthCopyLocked(plume::RenderFramebuffer *fb, plume::RenderFormat depth_format, uint32_t source_slot, uint32_t w,
                       uint32_t h) {
  VideoState &s = State();
  if (!fb || source_slot == kInvalidDescriptor || !s.command_list)
    return false;
  plume::RenderPipeline *pipeline = DepthPipeline(s, depth_format);
  if (!pipeline)
    return false;
  plume::RenderCommandList *cmd = s.command_list;
  UtilityPush push{};
  push.scale[0] = 1.0f / float(w);
  push.scale[1] = 1.0f / float(h);
  push.translate[0] = float(w);
  push.translate[1] = float(h);
  push.texture_index = source_slot;
  push.sampler_index = kPointClampSamplerSlot;
  cmd->setGraphicsPipelineLayout(s.utility_layout.get());
  cmd->setGraphicsDescriptorSet(s.texture_set.get(), 0);
  cmd->setGraphicsDescriptorSet(s.sampler_set.get(), 1);
  cmd->setFramebuffer(fb);
  cmd->setViewports(plume::RenderViewport(0.0f, 0.0f, float(w), float(h)));
  cmd->setScissors(plume::RenderRect(0, 0, int32_t(w), int32_t(h)));
  cmd->setPipeline(pipeline);
  cmd->setGraphicsPushConstants(0, &push, 0, sizeof(push));
  cmd->drawInstanced(3, 1, 0, 0);
  return true;
}

bool SampleGridCopyLocked(HostSurface *source, HostSurface *target) {
  VideoState &s = State();
  plume::RenderPipeline *pipeline = target->depth ? DepthPipeline(s, target->format) : Pipeline(s, target->format, 0);
  const uint32_t source_slot = SurfaceSampleSlotLocked(source);
  HostSurface *const colors[] = {target};
  plume::RenderFramebuffer *framebuffer =
      target->depth ? GetFramebufferLocked(nullptr, 0, target) : GetFramebufferLocked(colors, 1, nullptr);
  if (!pipeline || source_slot == kInvalidDescriptor || !framebuffer)
    return false;
  plume::RenderCommandList *cmd = s.command_list;
  TransitionSurfaceLocked(source, plume::RenderTextureLayout::SHADER_READ);
  TransitionSurfaceLocked(target, target->depth ? plume::RenderTextureLayout::DEPTH_WRITE
                                                : plume::RenderTextureLayout::COLOR_WRITE);
  const uint32_t source_width = source->scale.Size(source->width);
  const uint32_t source_height = source->scale.Size(source->height);
  const uint32_t width = target->scale.Size(source->width * 2);
  const uint32_t height = target->scale.Size(source->height * 2);
  UtilityPush push{};
  push.scale[0] = 1.0f / float(source_width);
  push.scale[1] = 1.0f / float(source_height);
  push.translate[0] = float(source_width);
  push.translate[1] = float(source_height);
  push.texture_index = source_slot;
  push.sampler_index = kPointClampSamplerSlot;
  cmd->setGraphicsPipelineLayout(s.utility_layout.get());
  cmd->setGraphicsDescriptorSet(s.texture_set.get(), 0);
  cmd->setGraphicsDescriptorSet(s.sampler_set.get(), 1);
  cmd->setFramebuffer(framebuffer);
  cmd->setViewports(plume::RenderViewport(0.0f, 0.0f, float(width), float(height)));
  cmd->setScissors(plume::RenderRect(0, 0, int32_t(std::min(width, target->scale.Size(target->width))),
                                     int32_t(std::min(height, target->scale.Size(target->height)))));
  cmd->setPipeline(pipeline);
  cmd->setGraphicsPushConstants(0, &push, 0, sizeof(push));
  cmd->drawInstanced(3, 1, 0, 0);
  return true;
}

bool UiTwinFillLocked(HostSurface *twin) {
  VideoState &s = State();
  HostSurface *scene = twin->ui_twin_of;
  twin->ui_twin_fill = false;
  if (g_pass.failed || !scene || !scene->texture || !twin->texture || !s.command_list)
    return false;
  plume::RenderPipeline *pipeline = Pipeline(s, twin->format, kBilinear);
  const uint32_t source_slot = SurfaceSampleSlotLocked(scene);
  HostSurface *const colors[] = {twin};
  plume::RenderFramebuffer *framebuffer = GetFramebufferLocked(colors, 1, nullptr);
  if (!pipeline || source_slot == kInvalidDescriptor || !framebuffer)
    return false;
  static const uint32_t kLabel = gpu_profile::Label("UI twin fill");
  gpu_profile::Mark(s, kLabel);
  plume::RenderCommandList *cmd = s.command_list;
  TransitionSurfaceLocked(scene, plume::RenderTextureLayout::SHADER_READ);
  TransitionSurfaceLocked(twin, plume::RenderTextureLayout::COLOR_WRITE);
  const uint32_t source_width = scene->scale.Size(scene->width);
  const uint32_t source_height = scene->scale.Size(scene->height);
  const uint32_t width = twin->scale.Size(twin->width);
  const uint32_t height = twin->scale.Size(twin->height);
  UtilityPush push{};
  push.scale[0] = 1.0f / float(source_width);
  push.scale[1] = 1.0f / float(source_height);
  push.translate[0] = float(source_width);
  push.translate[1] = float(source_height);
  push.texture_index = source_slot;
  push.sampler_index = kLinearClampSamplerSlot;
  cmd->setGraphicsPipelineLayout(s.utility_layout.get());
  cmd->setGraphicsDescriptorSet(s.texture_set.get(), 0);
  cmd->setGraphicsDescriptorSet(s.sampler_set.get(), 1);
  cmd->setFramebuffer(framebuffer);
  cmd->setViewports(plume::RenderViewport(0.0f, 0.0f, float(width), float(height)));
  cmd->setScissors(plume::RenderRect(0, 0, int32_t(width), int32_t(height)));
  cmd->setPipeline(pipeline);
  cmd->setGraphicsPushConstants(0, &push, 0, sizeof(push));
  cmd->drawInstanced(3, 1, 0, 0);
  ++twin->writes;
  twin->write_seq = ++g_surface_write_seq;
  g_blur_color_write_last = twin->write_seq;
  twin->blur_inherit_checked = g_blur_color_write_last;
  return true;
}

HostSurface *UiDepthPassLocked(HostSurface *depth, bool begin, const plume::RenderRect *rects, uint32_t rect_count) {
  VideoState &s = State();
  UiScalePass &p = g_pass;
  if (p.depth_failed || !UiRedirectedLocked() || !depth || !depth->depth || !depth->texture ||
      depth->samples != plume::RenderSampleCount::COUNT_1 || depth->scale == UiScale() || !s.command_list)
    return nullptr;
  plume::RenderPipeline *pipeline = DepthPipeline(s, depth->format);
  if (!pipeline)
    return nullptr;
  HostSurface *ui = UiDepthSurfaceLocked(depth);
  const uint32_t source_slot = SurfaceSampleSlotLocked(depth);
  if (!ui || source_slot == kInvalidDescriptor)
    return nullptr;
  if (p.depth_target != ui || p.depth_generation != ui->generation || !p.depth_framebuffer) {
    Video::RetireLocked(std::move(p.depth_framebuffer));
    p.depth_framebuffer = s.device->createFramebuffer(plume::RenderFramebufferDesc(nullptr, 0, ui->texture.get()));
    p.depth_target = ui;
    p.depth_generation = ui->generation;
    if (!p.depth_framebuffer)
      return nullptr;
  }
  static const uint32_t kLabel = gpu_profile::Label("UI depth upscale");
  gpu_profile::Mark(s, kLabel);
  plume::RenderCommandList *cmd = s.command_list;
  plume::RenderTextureBarrier barriers[2];
  uint32_t count = 0;
  if (depth->layout != plume::RenderTextureLayout::SHADER_READ) {
    barriers[count++] = plume::RenderTextureBarrier(depth->texture.get(), plume::RenderTextureLayout::SHADER_READ);
    depth->layout = plume::RenderTextureLayout::SHADER_READ;
  }
  if (ui->layout != plume::RenderTextureLayout::DEPTH_WRITE) {
    barriers[count++] = plume::RenderTextureBarrier(ui->texture.get(), plume::RenderTextureLayout::DEPTH_WRITE);
    ui->layout = plume::RenderTextureLayout::DEPTH_WRITE;
  }
  if (count)
    cmd->barriers(plume::RenderBarrierStage::GRAPHICS, nullptr, 0, barriers, count);
  const uint32_t source_width = depth->scale.Size(depth->width);
  const uint32_t source_height = depth->scale.Size(depth->height);
  const uint32_t width = ui->scale.Size(ui->width);
  const uint32_t height = ui->scale.Size(ui->height);
  UtilityPush push{};
  push.scale[0] = 1.0f / float(source_width);
  push.scale[1] = 1.0f / float(source_height);
  push.translate[0] = float(source_width);
  push.translate[1] = float(source_height);
  push.texture_index = source_slot;
  push.sampler_index = kPointClampSamplerSlot;
  cmd->setGraphicsPipelineLayout(s.utility_layout.get());
  cmd->setGraphicsDescriptorSet(s.texture_set.get(), 0);
  cmd->setGraphicsDescriptorSet(s.sampler_set.get(), 1);
  cmd->setFramebuffer(p.depth_framebuffer.get());
  // The stencil is not the scene's (a shader cannot write it): 0, as cleared.
  if (begin && plume::RenderFormatIsStencil(ui->format))
    cmd->clearDepthStencil(false, true, 0.0f, 0);
  cmd->setViewports(plume::RenderViewport(0.0f, 0.0f, float(width), float(height)));
  cmd->setPipeline(pipeline);
  cmd->setGraphicsPushConstants(0, &push, 0, sizeof(push));
  if (!rects) {
    cmd->setScissors(plume::RenderRect(0, 0, int32_t(width), int32_t(height)));
    cmd->drawInstanced(3, 1, 0, 0);
  }
  for (uint32_t i = 0; rects && i < rect_count; ++i) {  // ssasr-nx (2026-12-01, ssasr_ui_depth_partial)
    cmd->setScissors(rects[i]);
    cmd->drawInstanced(3, 1, 0, 0);
  }
  ++ui->writes;
  ui->write_seq = ++g_surface_write_seq;  // blur-nx (2026-11-18): written whole now (as the colour pass below)
  if (begin) {
    RedirectDepthToUiLocked();
    banjo::renut_gpu::CountUiDepth(true);
  }
  return ui;
}

void UiScaleForgetTargetLocked(const HostSurface *surface) {
  UiScalePass &p = g_pass;
  if (p.target == surface) {
    Video::RetireLocked(std::move(p.framebuffer));
    p.target = nullptr;
  }
  if (p.depth_target == surface) {
    Video::RetireLocked(std::move(p.depth_framebuffer));
    p.depth_target = nullptr;
  }
}

bool UiScaleAfterCompositeLocked(HostSurface *surface) {
  NoteCompositeLocked();
  VideoState &s = State();
  if (g_pass.failed || !surface || surface->depth || !surface->texture ||
      surface->samples != plume::RenderSampleCount::COUNT_1 || surface->scale == UiScale() || UiRedirectedLocked() ||
      !s.command_list) {
    if (surface && surface->scale == UiScale())
      banjo::renut_gpu::CountUiUpscale(false);
    return false;
  }
  const int32_t chosen = banjo::renut_gpu::UpscaleFilter();
  const uint32_t filter = chosen == 2 ? kEasu : chosen == 1 ? kBicubic : kBilinear;
  plume::RenderPipeline *pipeline = Pipeline(s, surface->format, filter);
  if (!pipeline)
    return false;
  HostSurface *ui = UiSurfaceLocked(surface);
  const uint32_t source_slot = SurfaceSampleSlotLocked(surface);
  if (!ui || source_slot == kInvalidDescriptor)
    return false;
  // banjo-nx (2026-11-24, banjo_renut_ui_scale_handover): the pass writes every pixel of the UI target, so a resolve
  // left in its image (the front buffer) takes that image first, as at a whole clear. Before the framebuffer's check:
  // the target then has another image (and generation).
  HandOverBeforeWholeWriteLocked(ui);
  UiScalePass &p = g_pass;
  if (p.target != ui || p.target_generation != ui->generation || !p.framebuffer) {
    const plume::RenderTexture *colors[1] = {ui->texture.get()};
    Video::RetireLocked(std::move(p.framebuffer));
    p.framebuffer = s.device->createFramebuffer(plume::RenderFramebufferDesc(colors, 1, nullptr));
    p.target = ui;
    p.target_generation = ui->generation;
    if (!p.framebuffer)
      return false;
  }
  const uint32_t source_width = surface->scale.Size(surface->width);
  const uint32_t source_height = surface->scale.Size(surface->height);
  const uint32_t width = ui->scale.Size(ui->width);
  const uint32_t height = ui->scale.Size(ui->height);
  const double stops = banjo::renut_gpu::UpscaleSharpness();
  plume::RenderPipeline *rcas = filter == kEasu && stops >= 0.0 ? Pipeline(s, surface->format, kRcas) : nullptr;
  const bool sharpen = rcas && MakeSharpenTarget(s, p.sharpen, width, height, surface->format);
  static const uint32_t kLabel = gpu_profile::Label("UI upscale");
  gpu_profile::Mark(s, kLabel);
  plume::RenderCommandList *cmd = s.command_list;
  // One barrier for both (plume's deko3d back end merges a call's transitions). The UI target is not cleared: the pass
  // writes every pixel, without blending and with the whole write mask (a partial one would read the target back).
  plume::RenderTextureBarrier barriers[3];
  uint32_t count = 0;
  if (surface->layout != plume::RenderTextureLayout::SHADER_READ) {
    barriers[count++] = plume::RenderTextureBarrier(surface->texture.get(), plume::RenderTextureLayout::SHADER_READ);
    surface->layout = plume::RenderTextureLayout::SHADER_READ;
  }
  if (ui->layout != plume::RenderTextureLayout::COLOR_WRITE) {
    barriers[count++] = plume::RenderTextureBarrier(ui->texture.get(), plume::RenderTextureLayout::COLOR_WRITE);
    ui->layout = plume::RenderTextureLayout::COLOR_WRITE;
  }
  if (sharpen && p.sharpen.layout != plume::RenderTextureLayout::COLOR_WRITE) {
    barriers[count++] = plume::RenderTextureBarrier(p.sharpen.texture.get(), plume::RenderTextureLayout::COLOR_WRITE);
    p.sharpen.layout = plume::RenderTextureLayout::COLOR_WRITE;
  }
  if (count)
    cmd->barriers(plume::RenderBarrierStage::GRAPHICS, nullptr, 0, barriers, count);

  UtilityPush push{};
  push.scale[0] = 1.0f / float(source_width);
  push.scale[1] = 1.0f / float(source_height);
  push.translate[0] = float(source_width);
  push.translate[1] = float(source_height);
  push.texture_index = source_slot;
  push.sampler_index = kLinearClampSamplerSlot;
  cmd->setGraphicsPipelineLayout(s.utility_layout.get());
  cmd->setGraphicsDescriptorSet(s.texture_set.get(), 0);
  cmd->setGraphicsDescriptorSet(s.sampler_set.get(), 1);
  cmd->setFramebuffer(sharpen ? p.sharpen.framebuffer.get() : p.framebuffer.get());
  cmd->setViewports(plume::RenderViewport(0.0f, 0.0f, float(width), float(height)));
  cmd->setScissors(plume::RenderRect(0, 0, int32_t(width), int32_t(height)));
  cmd->setPipeline(pipeline);
  cmd->setGraphicsPushConstants(0, &push, 0, sizeof(push));
  cmd->drawInstanced(3, 1, 0, 0);
  if (sharpen) {
    static const uint32_t kSharpenLabel = gpu_profile::Label("UI sharpen");
    gpu_profile::Mark(s, kSharpenLabel);
    const plume::RenderTextureBarrier read(p.sharpen.texture.get(), plume::RenderTextureLayout::SHADER_READ);
    cmd->barriers(plume::RenderBarrierStage::GRAPHICS, nullptr, 0, &read, 1);
    p.sharpen.layout = plume::RenderTextureLayout::SHADER_READ;
    push.scale[0] = 1.0f / float(width);
    push.scale[1] = 1.0f / float(height);
    push.translate[0] = float(width);
    push.translate[1] = float(height);
    push.texture_index = p.sharpen.slot;
    push.sampler_index = kPointClampSamplerSlot;
    push.param0 = float(std::exp2(-stops));
    cmd->setFramebuffer(p.framebuffer.get());
    cmd->setPipeline(rcas);
    cmd->setGraphicsPushConstants(0, &push, 0, sizeof(push));
    cmd->drawInstanced(3, 1, 0, 0);
  }

  ++ui->writes;  // banjo_renut_resolve_skip: the target changed
  // blur-nx (2026-11-18, the band at the top of the race at any internal height but the display's): the pass writes the
  // whole UI target, so it is written now, after every other view of its EDRAM. Without this its write_seq stayed at the
  // last frame's HUD, and the HUD's first blended draw (InheritEdramBeforeDrawLocked, blur_renut_edram_inherit) took the
  // post-processing buffers drawn over the same tiles earlier in the frame (1024x512, 512x256, 320x180 at base 000; at
  // the console's scale, as the UI target is in handheld mode) over its top rows. On the console the composite is the
  // newest write there. At the display's height no UI target is used, so 720 showed nothing.
  ui->write_seq = ++g_surface_write_seq;
  g_blur_color_write_last = ui->write_seq;
  ui->blur_inherit_checked = g_blur_color_write_last;
  RedirectToUiSurfaceLocked();
  banjo::renut_gpu::CountUiUpscale(true);
  return true;
}

}  // namespace renut::gpu
