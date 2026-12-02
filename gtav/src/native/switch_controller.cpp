#include "switch_controller.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/image_decode.h>

#include <cstddef>
#include <mutex>
#include <vector>

REXCVAR_DECLARE(bool, gtav_switch_buttons);

namespace gtav::assets {
extern const uint8_t kSwitchControllerPng[];
extern const size_t kSwitchControllerPngSize;
}  // namespace gtav::assets

namespace gtav::native {

namespace {

constexpr uint64_t kXboxControllerTexture = 0x85C0712BF9A621B6ull;

struct Image {
  std::vector<uint8_t> rgba;
  int width = 0, height = 0;
};

const Image& SwitchController() {
  static Image image;
  static std::once_flag once;
  std::call_once(once, [] {
    image.rgba = rex::ui::DecodeImageRGBA(assets::kSwitchControllerPng, assets::kSwitchControllerPngSize, image.width,
                                          image.height);
    if (image.rgba.empty()) REXLOG_WARN("[buttons] the Switch controller picture does not decode");
  });
  return image;
}

}  // namespace

bool ReplaceWithSwitchController(uint64_t content_hash, DecodedTexture* texture) {
  if (content_hash != kXboxControllerTexture || !REXCVAR_GET(gtav_switch_buttons)) return false;
  const Image& image = SwitchController();
  if (image.rgba.empty()) return false;
  *texture = DecodedTexture{};
  texture->format = plume::RenderFormat::R8G8B8A8_UNORM;
  texture->width = uint32_t(image.width);
  texture->height = uint32_t(image.height);
  texture->mip_count = 1;
  texture->mips[0] = {0, uint32_t(image.width), uint32_t(image.height), uint32_t(image.width)};
  texture->data = image.rgba;
  return true;
}

}  // namespace gtav::native
