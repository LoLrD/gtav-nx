#include "renut_engine/gpu/backend/texture_shot.h"

#include "renut_engine/gpu/backend/render_thread.h"
#include "renut_engine/gpu/backend/video.h"
#include "renut_engine/gpu/backend/video_internal.h"
#include "renut_engine/gpu/banjo_renut_tuning.h"
#include "renut_engine/gpu/log.h"
#include "renut_engine/gpu/render/draw.h"
#include "renut_engine/gpu/render/textures.h"

#include <fmt/format.h>
#include <plume_render_interface.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <utility>

namespace renut::gpu {
namespace {

constexpr uint32_t kRowAlign = 256;

struct Picture {
  std::unique_ptr<plume::RenderBuffer> buffer;
  uint32_t row_bytes, row_pitch, rows;
};

void CopyLocked(VideoState& s, uint32_t texture, std::string& about, std::vector<Picture>& pictures) {
  HostTexture* t = FindHostTextureLocked(texture);
  if (!t || !t->texture || plume::RenderFormatBlockWidth(t->host_format) != 1) {
    about += fmt::format("texture {:08X} missing\n", texture);
    return;
  }
  const uint32_t texel = plume::RenderFormatSize(t->host_format);
  const uint32_t layers = t->dimension == TextureDimension::Cube ? 6 : 1;
  about += fmt::format("texture {:08X} guest {}x{} drawn {}\n", texture, t->width, t->height, t->gpu_written);
  FlushResolveMipsLocked(*t);
  TransitionTextureLocked(t, plume::RenderTextureLayout::COPY_SOURCE);
  for (uint32_t level = 0; level < t->mip_levels; ++level) {
    const uint32_t width = std::max(1u, t->alloc_width >> level), height = std::max(1u, t->alloc_height >> level);
    const uint32_t row_bytes = width * texel, row_pitch = (row_bytes + kRowAlign - 1) / kRowAlign * kRowAlign;
    for (uint32_t layer = 0; layer < layers; ++layer) {
      auto buffer = s.device->createBuffer(plume::RenderBufferDesc::ReadbackBuffer(uint64_t(row_pitch) * height));
      if (!buffer) {
        about += fmt::format("level {} layer {} no memory\n", level, layer);
        continue;
      }
      const plume::RenderBox box(0, 0, int32_t(width), int32_t(height), 0, 1);
      s.command_list->copyTextureRegion(
          plume::RenderTextureCopyLocation::PlacedFootprint(buffer.get(), t->host_format, width, height, 1, row_pitch / texel, 0),
          plume::RenderTextureCopyLocation::Subresource(t->texture.get(), level, layer), 0, 0, 0, &box);
      about += fmt::format("picture {:08X} level {} layer {} width {} height {} format {} bytes {}\n", texture, level, layer, width,
                           height, int(t->host_format), row_bytes * height);
      pictures.push_back({std::move(buffer), row_bytes, row_pitch, height});
    }
  }
  TransitionTextureLocked(t, plume::RenderTextureLayout::SHADER_READ);
}

void SaveLocked(const std::string& file, std::string about, const std::vector<uint32_t>& textures) {
  VideoState& s = State();
  if (!Video::EnsureCommandListLocked()) return;
  std::vector<Picture> pictures;
  for (const uint32_t texture : textures) CopyLocked(s, texture, about, pictures);
  ForgetBoundGraphicsStateLocked();
  detail::SubmitAndWaitLocked(s);

  const std::filesystem::path path = banjo::renut_gpu::NextToExecutable(file);
  std::filesystem::create_directories(path.parent_path());
  about += "\n";
  std::FILE* out = std::fopen(path.string().c_str(), "wb");
  if (!out) {
    RGPU_WARN("[shot] {} cannot be written", path.string());
    return;
  }
  size_t missing = about.size() - std::fwrite(about.data(), 1, about.size(), out);
  for (Picture& p : pictures) {
    const auto* rows = static_cast<const uint8_t*>(p.buffer->map());
    for (uint32_t y = 0; rows && y < p.rows; ++y)
      missing += p.row_bytes - std::fwrite(rows + size_t(y) * p.row_pitch, 1, p.row_bytes, out);
    if (rows) p.buffer->unmap();
    else missing += size_t(p.row_bytes) * p.rows;
  }
  missing += std::fclose(out) != 0;
  RGPU_INFO("[shot] {}: {} pictures, {} bytes missing", path.string(), pictures.size(), missing);
}

}  // namespace

void SaveTextures(std::string file, std::string about, std::vector<uint32_t> textures) {
  render_thread::Queue([file = std::move(file), about = std::move(about), textures = std::move(textures)] {
    SaveLocked(file, about, textures);
  });
}

}  // namespace renut::gpu
