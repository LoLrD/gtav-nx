#pragma once

#include <cstdint>
#include <filesystem>

#include <plume_render_interface.h>
#include <rex/types.h>

namespace renut::gpu {

struct HostSurface;
struct PresentImage;
struct VideoState;

struct HudDraw {
  uint64_t pixel_shader = 0;
  u32 blend_control = 0;
  u32 color_mask = 0;
  u32 count = 0;
  u32 copy_va = 0;
};

enum class HudPlace : uint8_t { kPicture, kBoth, kCopyBack };

struct HudPicture {
  plume::RenderTexture *layer = nullptr;
  uint32_t turn = 0;
  bool begun = false;
  bool whole = false;
  int32_t take = 0;
};

struct LsfgSceneTarget {
  plume::RenderTexture *texture = nullptr;
  plume::RenderFramebuffer *framebuffer = nullptr;
  uint32_t width = 0, height = 0, turn = 0;
};

extern const HostSurface *g_hud_target;

inline bool HudLayerHolds(const HostSurface *surface) { return g_hud_target && surface == g_hud_target; }
bool HudLayerTargetsLocked(u32 surface_va);
void HudLayerDrawnLocked();
void HudLayerWipedLocked();
bool HudLayerWanted();
bool HudLayerBeginLocked(VideoState &s, HostSurface *target);
void HudLayerEndLocked();
void HudLayerForgetTargetLocked(const HostSurface *surface);
void HudLayerNoteCopyLocked(const HostSurface *source, u32 texture_va);
void HudLayerSpoilLocked(const char *what);
HudPlace HudLayerPlaceLocked(const HudDraw &draw);
plume::RenderViewport HudCopyBackViewport(plume::RenderViewport viewport, float scale);
plume::RenderFramebuffer *HudLayerFramebufferLocked(HostSurface *target, HostSurface *depth);
HudPicture HudLayerPictureLocked();
plume::RenderFramebuffer *HudLayerOverlayFramebufferLocked(plume::RenderTexture *picture, plume::RenderTexture *layer);
void HudLayerServeTakeLocked(VideoState &s, const PresentImage *image);
std::filesystem::path HudTakeFile(int32_t take, const char *name);

void RecordPictureLocked(VideoState &s, const PresentImage &image, plume::RenderTexture *target,
                         plume::RenderFramebuffer *framebuffer, uint32_t width, uint32_t height);
LsfgSceneTarget LsfgSceneTargetLocked(VideoState &s, uint32_t width, uint32_t height);

}  // namespace renut::gpu
