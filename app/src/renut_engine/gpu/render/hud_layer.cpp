#include "renut_engine/gpu/render/hud_layer.h"

#include "renut_engine/gpu/backend/backend.h"
#include "renut_engine/gpu/backend/video.h"
#include "renut_engine/gpu/backend/video_internal.h"
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/render/hud_layer_rule.h"
#include "renut_engine/gpu/render/surfaces.h"
#include "renut_engine/gpu/render/textures.h"

#include <fmt/format.h>
#include <rex/cvar.h>
#include <rex/filesystem.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_lsfg_hud_layer, true, "GTAV/Renut",
                    "Frame generation (LSFG) works on the picture before the interface: the interface is also drawn into "
                    "a layer of its own, which goes over the generated frame unmoved. The real frame is drawn as before. "
                    "false: the generated frame is made from the finished picture, the interface moves with it");
REXCVAR_DEFINE_INT32(gtav_lsfg_hud_take, 0, "GTAV/Renut",
                     "Test: each time this changes, the next frame's picture before the interface, the interface's layer "
                     "and the finished picture go to capturas as hud_N_before, hud_N_layer and hud_N_after "
                     "(tools/mac/hud_exact.py compares them)");

namespace renut::gpu {

const HostSurface *g_hud_target = nullptr;

namespace {

constexpr plume::RenderFormat kLayerFormat = plume::RenderFormat::R8G8B8A8_UNORM;
constexpr plume::RenderFormat kPictureFormat = plume::RenderFormat::B8G8R8A8_UNORM;

struct Picture {
  std::unique_ptr<plume::RenderTexture> texture;
  std::unique_ptr<plume::RenderFramebuffer> framebuffer;
  uint32_t width = 0, height = 0;
};

struct Framebuffer {
  uint64_t target_generation = 0, depth_generation = 0;
  const HostSurface *depth = nullptr;
  uint32_t turn = 0;
  std::unique_ptr<plume::RenderFramebuffer> framebuffer;
};

struct Layer {
  std::array<Picture, 2> layers;
  Picture before, after;
  std::vector<Framebuffer> framebuffers;
  std::unique_ptr<plume::RenderFramebuffer> overlay;
  HudPicture picture;
  uint64_t writes = 0, drawn = 0, held = 0;
  bool wiped = false;
  u32 copy_va = 0;
  int32_t take = 0, taken = 0;
  bool unavailable = false;
  std::unordered_set<uint64_t> told;
};
Layer g_layer;

bool Make(VideoState &s, Picture &p, uint32_t width, uint32_t height, plume::RenderFormat format) {
  if (p.framebuffer && p.width == width && p.height == height) return true;
  Video::RetireLocked(std::move(p.framebuffer));
  Video::RetireLocked(std::move(p.texture));
  plume::RenderTextureDesc desc = plume::RenderTextureDesc::Texture2D(width, height, 1, format);
  desc.flags |= plume::RenderTextureFlag::RENDER_TARGET | plume::RenderTextureFlag::NO_COMPRESSION;
  p.texture = s.device->createTexture(desc);
  const plume::RenderTexture *attachment = p.texture.get();
  p.framebuffer = p.texture ? s.device->createFramebuffer(plume::RenderFramebufferDesc(&attachment, 1)) : nullptr;
  p.width = width;
  p.height = height;
  return p.framebuffer != nullptr;
}

void ForgetFramebuffers() {
  for (Framebuffer &f : g_layer.framebuffers) Video::RetireLocked(std::move(f.framebuffer));
  g_layer.framebuffers.clear();
}

void MakeUnavailable(const std::string &why) {
  g_layer.unavailable = true;
  RGPU_WARN("[lsfg hud] no layer for the interface: {}; frame generation works on the finished picture", why);
}

bool InOrder(const plume::RenderComponentMapping &m) {
  using S = plume::RenderSwizzle;
  return (m.r == S::IDENTITY || m.r == S::R) && (m.g == S::IDENTITY || m.g == S::G) && (m.b == S::IDENTITY || m.b == S::B);
}

std::string BlendText(u32 word) {
  constexpr const char *kFactors[] = {"0",  "1",    "?",  "?",    "SC", "1-SC", "SA", "1-SA", "DC",
                                      "1-DC", "DA", "1-DA", "CC", "1-CC", "CA", "1-CA", "SAsat"};
  constexpr const char *kOperations[] = {"+", "-", "min", "max", "rev-", "?", "?", "?"};
  const auto factor = [&](u32 f) { return f < std::size(kFactors) ? kFactors[f] : "?"; };
  return fmt::format("{} {} {}", factor(word & 31u), kOperations[(word >> 5) & 7u], factor((word >> 8) & 31u));
}

bool WriteTexture(VideoState &s, const Picture &p, plume::RenderFormat format, const std::filesystem::path &file) {
  const uint32_t row = (p.width + 63) & ~63u;
  auto readback = s.device->createBuffer(plume::RenderBufferDesc::ReadbackBuffer(uint64_t(row) * p.height * 4));
  if (!readback || !Video::EnsureCommandListLocked()) return false;
  plume::RenderCommandList *cmd = s.command_list;
  cmd->setFramebuffer(nullptr);
  cmd->barriers(plume::RenderBarrierStage::COPY,
                plume::RenderTextureBarrier(p.texture.get(), plume::RenderTextureLayout::COPY_SOURCE));
  cmd->copyTextureRegion(
      plume::RenderTextureCopyLocation::PlacedFootprint(readback.get(), format, p.width, p.height, 1, row),
      plume::RenderTextureCopyLocation::Subresource(p.texture.get()));
  detail::SubmitAndWaitLocked(s);
  const auto *data = static_cast<const char *>(readback->map());
  if (!data) return false;
  std::ofstream out(file, std::ios::binary);
  bool any = false;
  for (uint32_t y = 0; y < p.height; ++y) {
    const char *line = data + size_t(y) * row * 4;
    out.write(line, std::streamsize(p.width) * 4);
    any = any || std::any_of(line, line + size_t(p.width) * 4, [](char c) { return c != 0; });
  }
  readback->unmap();
  return any;
}

}  // namespace

bool HudLayerWanted() { return REXCVAR_GET(gtav_lsfg_hud_layer) && !g_layer.unavailable; }

bool HudLayerTargetsLocked(u32 surface_va) { return g_hud_target && GetHostSurfaceLocked(surface_va) == g_hud_target; }

void HudLayerDrawnLocked() { ++g_layer.drawn; }

void HudLayerWipedLocked() {
  ++g_layer.drawn;
  g_layer.wiped = true;
}

bool HudLayerBeginLocked(VideoState &s, HostSurface *target) {
  Layer &l = g_layer;
  HudLayerEndLocked();
  l.picture = {};
  const int32_t take = REXCVAR_GET(gtav_lsfg_hud_take);
  l.take = take != l.taken ? take : 0;
  if (!l.take && !HudLayerWanted()) return false;
  const HostTexture *front = s.last_front_buffer ? FindHostTextureLocked(s.last_front_buffer) : nullptr;
  if (!target || !target->texture || target->depth || target->samples != plume::RenderSampleCount::COUNT_1 || !front ||
      !Video::EnsureCommandListLocked())
    return false;
  const plume::RenderComponentMapping &mapping = front->view_desc.componentMapping;
  if (!InOrder(mapping)) {
    if (!l.unavailable) MakeUnavailable("the front buffer's channels are in another order");
    return false;
  }
  const uint32_t width = target->scale.Size(target->width), height = target->scale.Size(target->height);
  LsfgSceneTarget scene;
#if defined(RENUT_LSFG)
  if (HudLayerWanted()) scene = LsfgSceneTargetLocked(s, width, height);
#endif
  if (!scene.framebuffer && !l.take) return false;

  PresentImage image;
  image.texture = target->texture.get();
  image.layout = &target->layout;
  image.descriptor = DepthImageViewSlotLocked(target->texture.get(), target->format, target->handover_views, mapping);
  image.width = image.source_width = width;
  image.height = image.source_height = height;
  Picture &layer = l.layers[scene.turn];
  if (layer.width != width || layer.height != height) ForgetFramebuffers();
  if (image.descriptor == kInvalidDescriptor || !Make(s, layer, width, height, kLayerFormat)) {
    MakeUnavailable("its images could not be made");
    return false;
  }
  if (scene.framebuffer)
    RecordPictureLocked(s, image, scene.texture, scene.framebuffer, scene.width, scene.height);
  if (l.take && Make(s, l.before, width, height, kPictureFormat))
    RecordPictureLocked(s, image, l.before.texture.get(), l.before.framebuffer.get(), width, height);

  plume::RenderCommandList *cmd = s.command_list;
  cmd->barriers(plume::RenderBarrierStage::GRAPHICS,
                plume::RenderTextureBarrier(layer.texture.get(), plume::RenderTextureLayout::COLOR_WRITE));
  cmd->setFramebuffer(layer.framebuffer.get());
  cmd->clearColor(0, plume::RenderColor(0.0f, 0.0f, 0.0f, 0.0f));
  l.picture = {layer.texture.get(), scene.turn, true, true};
  l.writes = target->writes;
  l.drawn = l.held = 0;
  l.wiped = false;
  l.copy_va = 0;
  g_hud_target = target;
  return true;
}

void HudLayerEndLocked() {
  if (!g_hud_target) return;
  if (g_hud_target->writes != g_layer.writes + g_layer.drawn)
    HudLayerSpoilLocked("a draw into its target that went past it");
  if (g_layer.wiped) HudLayerSpoilLocked("a clear of its target through another view");
  g_hud_target = nullptr;
}

void HudLayerForgetTargetLocked(const HostSurface *surface) {
  const auto uses = [&](const Framebuffer &f) { return f.depth == surface || f.target_generation == surface->generation; };
  if (std::any_of(g_layer.framebuffers.begin(), g_layer.framebuffers.end(), uses)) ForgetFramebuffers();
  if (HudLayerHolds(surface)) {
    HudLayerSpoilLocked("its target went in the middle of the frame");
    HudLayerEndLocked();
  }
}

void HudLayerNoteCopyLocked(const HostSurface *source, u32 texture_va) {
  if (HudLayerHolds(source)) g_layer.copy_va = texture_va;
}

void HudLayerSpoilLocked(const char *what) {
  g_layer.picture.whole = false;
  if (g_layer.told.insert(std::hash<std::string_view>{}(what)).second)
    RGPU_WARN("[lsfg hud] the interface's layer cannot hold {}: such frames are shown without the generated one", what);
}

HudPlace HudLayerPlaceLocked(const HudDraw &draw) {
  constexpr uint64_t kCopyBackShader = 0x20DE2217BB0E2ED2ull;
  if (draw.pixel_shader == kCopyBackShader && draw.copy_va && draw.copy_va == g_layer.copy_va) {
    g_layer.wiped = false;
    return HudPlace::kCopyBack;
  }
  const HudBlend blend = HudBlendOf(draw.blend_control, draw.color_mask);
  if (blend == HudBlend::kHeld) {
    ++g_layer.held;
    return HudPlace::kBoth;
  }
  if (blend == HudBlend::kNothing) return HudPlace::kPicture;
  g_layer.picture.whole = false;
  const uint64_t kind = draw.pixel_shader ^ (uint64_t(draw.blend_control & 0xFFFFu) << 32) ^ uint64_t(draw.color_mask) << 56;
  if (g_layer.told.insert(kind).second)
    RGPU_WARN("[lsfg hud] the interface's layer cannot hold a draw of ps {:016X}, blend {} ({:08X}), mask {:X}, count {}: "
              "such frames are shown without the generated one ({} kinds so far)", draw.pixel_shader,
              BlendText(draw.blend_control), draw.blend_control, draw.color_mask, draw.count, g_layer.told.size());
  return HudPlace::kPicture;
}

plume::RenderViewport HudCopyBackViewport(plume::RenderViewport viewport, float scale) {
  viewport.x = std::floor(viewport.x) + scale;
  viewport.y = std::floor(viewport.y) + scale;
  return viewport;
}

plume::RenderFramebuffer *HudLayerFramebufferLocked(HostSurface *target, HostSurface *depth) {
  Layer &l = g_layer;
  const uint64_t depth_generation = depth ? depth->generation : 0;
  for (const Framebuffer &f : l.framebuffers)
    if (f.target_generation == target->generation && f.depth == depth && f.depth_generation == depth_generation &&
        f.turn == l.picture.turn)
      return f.framebuffer.get();
  constexpr size_t kKept = 8;
  if (l.framebuffers.size() >= kKept) ForgetFramebuffers();
  const plume::RenderTexture *attachments[2] = {target->texture.get(), l.picture.layer};
  const plume::RenderTexture *depth_texture = depth && depth->texture ? depth->texture.get() : nullptr;
  plume::RenderFramebufferDesc desc = IsDeko3D() ? plume::RenderFramebufferDesc(attachments, 2, depth_texture)
                                                 : plume::RenderFramebufferDesc(attachments + 1, 1, depth_texture);
  desc.mirrorsFirst = true;
  Framebuffer made{target->generation, depth_generation, depth, l.picture.turn, State().device->createFramebuffer(desc)};
  l.framebuffers.push_back(std::move(made));
  return l.framebuffers.back().framebuffer.get();
}

HudPicture HudLayerPictureLocked() {
  HudLayerEndLocked();
  const HudPicture picture = g_layer.picture;
  g_layer.picture = {};
  return picture;
}

plume::RenderFramebuffer *HudLayerOverlayFramebufferLocked(plume::RenderTexture *picture, plume::RenderTexture *layer) {
  const plume::RenderTexture *attachments[2] = {picture, layer};
  plume::RenderFramebufferDesc desc(attachments, 2);
  desc.mirrorsFirst = true;
  Video::RetireLocked(std::move(g_layer.overlay));
  g_layer.overlay = State().device->createFramebuffer(desc);
  return g_layer.overlay.get();
}

std::filesystem::path HudTakeFile(int32_t take, const char *name) {
  const std::filesystem::path folder = rex::filesystem::GetExecutableFolder() / "capturas";
  std::error_code error;
  std::filesystem::create_directories(folder, error);
  return folder / fmt::format("hud_{}_{}", take, name);
}

void HudLayerServeTakeLocked(VideoState &s, const PresentImage *image) {
  Layer &l = g_layer;
  if (!l.take || !l.picture.begun || !image || !image->texture || image->descriptor == kInvalidDescriptor ||
      !Video::EnsureCommandListLocked() || !Make(s, l.after, l.before.width, l.before.height, kPictureFormat))
    return;
  RecordPictureLocked(s, *image, l.after.texture.get(), l.after.framebuffer.get(), l.after.width, l.after.height);
  WriteTexture(s, l.before, kPictureFormat, HudTakeFile(l.take, "before.bgra"));
  const bool any = WriteTexture(s, l.layers[l.picture.turn], kLayerFormat, HudTakeFile(l.take, "layer.rgba"));
  if (!any && l.held)
    RGPU_WARN("[lsfg hud] take {}: {} draws went into the layer and it is empty", l.take, l.held);
  WriteTexture(s, l.after, kPictureFormat, HudTakeFile(l.take, "after.bgra"));
  std::ofstream(HudTakeFile(l.take, "size.txt"))
      << l.after.width << ' ' << l.after.height << ' ' << (l.picture.whole ? "whole" : "spoilt") << '\n';
  RGPU_INFO("[lsfg hud] take {} written: {}x{}, the layer {}, {} of the {} draws into the picture went into it", l.take,
            l.after.width, l.after.height, l.picture.whole ? "whole" : "not whole", l.held, l.drawn);
  l.picture.take = l.taken = l.take;
  l.take = 0;
}

}  // namespace renut::gpu
