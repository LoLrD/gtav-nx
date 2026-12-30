// From mf2_nx (github.com/recomp-nx/mf2_nx at 03cb099df, GPL-3.0), app/src/cpu/mf2_bink_ffmpeg.cpp. Reference code of
// the natives library, not built: see natives/README.md. Port 1163 (2026-12-26). Mafia II (title 545407E6),
// Mafia2_ReleaseDLL.xex of title update 4, XDK 2.0.9328, image at 88000000. Bink 1 video by FFmpeg's bink decoder into
// the game's own planes, 89066FF8 (called by 890608B0 and 89060618). Audio, files and timing stay Bink's; the packet's
// words are swapped back first. For any game that uses BinkTextures.

// mf2_nx (2026-12-14): Mafia II's Bink 1 movies (BIKi: the menus' backgrounds, the logos, the cutscenes, the TV noise)
// decoded by FFmpeg's bink decoder on the host instead of RAD's decoder in guest code.
//
// The release DLL links Bink 1 (the BinkTextures way: the game's textures are Bink's frame buffers, its YUV planes in
// guest memory, two sets). The per-frame path (found from FFmpeg's bink_patterns table, which RAD's decoder shares, at
// 0x88126240, read by sub_89064CE0):
//   sub_890608B0(bink)              BinkDoFrame: sub_89060618(bink, 0x307)
//   sub_89060618(bink, flags)       the frame's audio packets ([bink +0x100] the frame's data, [+0x104] its size), then
//   sub_89066FF8(...)               the frame's video, into frame buffer set [FB +0x14] (the other set the previous
//                                   frame): r3 the BINKFRAMEBUFFERS, r4 / r5 a mask plane of changed 8x8 blocks and its
//                                   pitch (0: none), r6 the video data (a 32-bit size before each plane, the alpha plane
//                                   first when the file has one), r8 its end, r9 bink + 0x120, r10 flags, the stack's
//                                   +0x54 [bink +0x24] the file's flags (0x00100000 alpha); r3 back: the percentage of
//                                   8x8 blocks that changed;
//   sub_89064CE0(...)               one plane (alpha, Y, Cr, Cb in that order).
// BINKFRAMEBUFFERS: +4 / +8 the Y and alpha planes' size, +0xC / +0x10 the chroma planes', +0x14 the set decoded into,
// +0x18 + 48 * set: Y, Cr, Cb, alpha, each {allocate, buffer, pitch}.
//
// mf2_nx (2026-12-14, the first run: "ffmpeg: Unknown block type 10", "DC value went out of bounds", every frame back
// to RAD's decoder): the 360's Bink keeps a frame in memory as 32-bit words byte-swapped from the file (its PowerPC
// code reads them with lwz: sub_89060618 takes the audio packets' sizes so, from the frame's start [bink +0x100]),
// while the file is the PC's little-endian stream (the host's ffmpeg decodes the .bik files as they are, no warning).
// The packet is swapped back word by word, the words counted from the frame's start, before FFmpeg reads it.
//
// Here sub_89066FF8 hands the same bytes to FFmpeg (codec tag 'BIKi', the file's flags as its extradata: what FFmpeg's
// bink demuxer gives it) and writes its planes into the same set (store cards marked: Renut's textures over them); r3
// back 100 (every block changed). FFmpeg keeps its own previous frame, which is what the guest's other set holds. One
// FFmpeg decoder per Bink handle, reset at a movie's first frame. mf2_bink_ffmpeg 2 runs both and compares ([bink]
// lines), FFmpeg's picture shown; 0 is RAD's decoder as before. Audio, file reading and timing stay Bink's.
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include <libavutil/mem.h>
}

REXCVAR_DECLARE(bool, log_diagnostics);
REXCVAR_DEFINE_INT32(mf2_bink_ffmpeg, 1, "Game/Enhancements",
                     "Movies (Bink 1): 1 decoded by FFmpeg on the host; 0 RAD's decoder (guest code), as before; 2 both, "
                     "compared ([bink] log lines; FFmpeg's picture shown)")
    .range(0, 2)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_EXTERN(__imp__sub_89066FF8);

namespace {

constexpr uint32_t kFlagAlpha = 0x00100000u;
constexpr uint32_t kFrameSetBytes = 48;  // Y, Cr, Cb, alpha: {allocate, buffer, pitch}
constexpr int kDecoders = 4;

struct Decoder {
  uint32_t bink = 0, width = 0, height = 0, flags = 0;
  AVCodecContext *ctx = nullptr;
  uint64_t used = 0;
};

std::mutex g_mutex;  // the decoders (each is used by its movie's thread)
Decoder g_decoders[kDecoders];
uint64_t g_use = 0;
const AVCodec *g_codec = nullptr;
AVPacket *g_packet = nullptr;  // under g_mutex
AVFrame *g_frame = nullptr;
std::vector<uint8_t> g_data;  // the packet, padded as FFmpeg's readers need
std::atomic<uint32_t> g_errors{0}, g_compare_lines{0};
uint64_t g_frames = 0, g_ns = 0;

inline uint32_t Be32(const uint8_t *base, uint32_t va) {
  uint32_t v;
  std::memcpy(&v, base + va, 4);
  return __builtin_bswap32(v);
}

void CloseDecoder(Decoder &d) {
  if (d.ctx)
    avcodec_free_context(&d.ctx);
  d = Decoder{};
}

// The decoder of this handle (under g_mutex): a new one when the handle, the size or the flags differ, or at a movie's
// first frame.
Decoder *DecoderFor(uint32_t bink, uint32_t width, uint32_t height, uint32_t flags, bool first) {
  Decoder *found = nullptr, *oldest = &g_decoders[0];
  for (Decoder &d : g_decoders) {
    if (d.ctx && d.bink == bink)
      found = &d;
    if (!d.ctx || d.used < oldest->used)
      oldest = &d;
  }
  if (found && (first || found->width != width || found->height != height || found->flags != flags))
    CloseDecoder(*found);
  else if (found) {
    found->used = ++g_use;
    return found;
  }
  Decoder &d = found ? *found : *oldest;
  if (d.ctx)
    CloseDecoder(d);
  if (!g_codec)
    g_codec = avcodec_find_decoder(AV_CODEC_ID_BINKVIDEO);
  if (!g_codec)
    return nullptr;
  AVCodecContext *c = avcodec_alloc_context3(g_codec);
  if (!c)
    return nullptr;
  c->width = int(width);
  c->height = int(height);
  c->codec_tag = MKTAG('B', 'I', 'K', 'i');
  c->extradata = static_cast<uint8_t *>(av_mallocz(4 + AV_INPUT_BUFFER_PADDING_SIZE));
  if (!c->extradata) {
    avcodec_free_context(&c);
    return nullptr;
  }
  c->extradata_size = 4;
  std::memcpy(c->extradata, &flags, 4);  // little-endian, as the file has it
  c->thread_count = 1;
  if (avcodec_open2(c, g_codec, nullptr) < 0) {
    avcodec_free_context(&c);
    return nullptr;
  }
  d.bink = bink;
  d.width = width;
  d.height = height;
  d.flags = flags;
  d.ctx = c;
  d.used = ++g_use;
  return &d;
}

struct Plane {
  uint32_t buffer, pitch, width, height;
};

// The set's plane k (0 Y, 1 Cr, 2 Cb, 3 alpha) and its size.
Plane PlaneOf(const uint8_t *base, uint32_t fb, uint32_t set, int k) {
  const uint32_t at = fb + 0x18 + set * kFrameSetBytes + uint32_t(k) * 12;
  const bool luma = k == 0 || k == 3;
  return {Be32(base, at + 4), Be32(base, at + 8), Be32(base, fb + (luma ? 4 : 0xC)), Be32(base, fb + (luma ? 8 : 0x10))};
}

// FFmpeg's plane for the guest's plane k.
int FramePlane(int k) { return k == 0 ? 0 : k == 1 ? 2 : k == 2 ? 1 : 3; }

void Compare(const uint8_t *base, const Plane (&planes)[4], const std::vector<uint8_t> (&guest)[4], const AVFrame *f,
             uint32_t frame_num) {
  if (g_compare_lines.fetch_add(1) >= 40)
    return;
  double mean[4] = {0, 0, 0, 0}, swapped[2] = {0, 0};
  for (int k = 0; k < 4; ++k) {
    const Plane &p = planes[k];
    if (guest[k].empty() || !f->data[FramePlane(k)])
      continue;
    const int fw = k == 0 || k == 3 ? f->width : (f->width + 1) / 2, fh = k == 0 || k == 3 ? f->height : (f->height + 1) / 2;
    const uint32_t w = std::min<uint32_t>(uint32_t(fw), std::min(p.width, p.pitch)), h = std::min<uint32_t>(uint32_t(fh), p.height);
    uint64_t sum = 0, sum_swapped = 0;
    for (uint32_t y = 0; y < h; ++y)
      for (uint32_t x = 0; x < w; ++x) {
        const int g = guest[k][size_t(y) * p.pitch + x];
        sum += uint64_t(std::abs(g - int(f->data[FramePlane(k)][size_t(y) * f->linesize[FramePlane(k)] + x])));
        if (k == 1 || k == 2) {
          const int other = k == 1 ? 1 : 2;
          sum_swapped += uint64_t(std::abs(g - int(f->data[other][size_t(y) * f->linesize[other] + x])));
        }
      }
    if (w && h) {
      mean[k] = double(sum) / (double(w) * h);
      if (k == 1 || k == 2)
        swapped[k - 1] = double(sum_swapped) / (double(w) * h);
    }
  }
  (void)base;
  REXLOG_INFO("[bink] frame {}: |RAD - FFmpeg| per pixel Y {:.3f} Cr {:.3f} Cb {:.3f} alpha {:.3f} (Cr / Cb against the "
              "other chroma plane: {:.3f} / {:.3f})",
              frame_num, mean[0], mean[1], mean[2], mean[3], swapped[0], swapped[1]);
}

}  // namespace

extern "C" REX_FUNC(sub_89066FF8) {
  static const int mode = REXCVAR_GET(mf2_bink_ffmpeg);
  if (mode == 0) {
    __imp__sub_89066FF8(ctx, base);
    return;
  }
  const uint32_t fb = ctx.r3.u32, mask = ctx.r4.u32, data = ctx.r6.u32, end = ctx.r8.u32;
  const uint32_t bink = ctx.r9.u32 - 0x120;
  const uint32_t width = Be32(base, bink + 0), height = Be32(base, bink + 4), frame_num = Be32(base, bink + 0xC);
  const uint32_t flags = Be32(base, bink + 0x24);
  const uint32_t set = Be32(base, fb + 0x14) & 1;
  if (!fb || end <= data || end - data > (64u << 20) || !width || !height) {
    __imp__sub_89066FF8(ctx, base);
    return;
  }
  Plane planes[4];
  for (int k = 0; k < 4; ++k)
    planes[k] = PlaneOf(base, fb, set, k);

  // mf2_bink_ffmpeg 2: RAD's picture first (into the set), kept for the comparison.
  std::vector<uint8_t> guest[4];
  uint32_t guest_result = 100;
  if (mode == 2) {
    PPCContext saved = ctx;
    __imp__sub_89066FF8(ctx, base);
    guest_result = ctx.r3.u32;
    const uint64_t r3 = ctx.r3.u64;
    ctx = saved;
    ctx.r3.u64 = r3;
    for (int k = 0; k < 4; ++k)
      if (planes[k].buffer && planes[k].pitch && (k < 3 || (flags & kFlagAlpha)))
        guest[k].assign(base + planes[k].buffer, base + planes[k].buffer + size_t(planes[k].pitch) * planes[k].height);
  }

  const auto t0 = std::chrono::steady_clock::now();
  std::lock_guard<std::mutex> lock(g_mutex);
  Decoder *d = DecoderFor(bink, width, height, flags, frame_num == 1);
  if (!g_packet)
    g_packet = av_packet_alloc();
  if (!g_frame)
    g_frame = av_frame_alloc();
  bool ok = d && g_packet && g_frame;
  if (ok) {
    const uint32_t size = end - data;
    g_data.resize(size_t(size) + AV_INPUT_BUFFER_PADDING_SIZE);
    // The file's bytes back from the frame's 32-bit words (byte k of a word is the file's byte 3 - k).
    const uint32_t frame = Be32(base, bink + 0x100);
    if (((data - frame) & 3) == 0 && (size & 3) == 0) {
      for (uint32_t i = 0; i < size; i += 4) {
        uint32_t w;
        std::memcpy(&w, base + data + i, 4);
        w = __builtin_bswap32(w);
        std::memcpy(g_data.data() + i, &w, 4);
      }
    } else {
      for (uint32_t i = 0; i < size; ++i) {
        const uint32_t rel = data + i - frame;
        g_data[i] = base[frame + (rel & ~3u) + 3 - (rel & 3)];
      }
    }
    std::memset(g_data.data() + size, 0, AV_INPUT_BUFFER_PADDING_SIZE);
    av_packet_unref(g_packet);
    g_packet->data = g_data.data();
    g_packet->size = int(size);
    ok = avcodec_send_packet(d->ctx, g_packet) >= 0 && avcodec_receive_frame(d->ctx, g_frame) >= 0;
    g_packet->data = nullptr;
    g_packet->size = 0;
  }
  if (!ok) {
    if (g_errors.fetch_add(1) < 8)
      REXLOG_WARN("[bink] FFmpeg did not decode frame {} of the {}x{} movie (flags {:08X}){}", frame_num, width, height,
                  flags, mode == 1 ? ": RAD's decoder for it" : "");
    if (mode == 1)
      __imp__sub_89066FF8(ctx, base);
    return;
  }
  // mf2_nx (2026-12-14): a movie's first frame goes into both sets. The user saw one green frame at a movie's start:
  // the set not decoded yet shown once (its planes all 0: green), or a movie's before it. The decoded picture there
  // too: whichever set is shown first holds the first frame.
  const int sets = frame_num == 1 ? 2 : 1;
  for (int n = 0; n < sets; ++n) {
    for (int k = 0; k < 4; ++k) {
      const Plane p = n == 0 ? planes[k] : PlaneOf(base, fb, set ^ 1, k);
      const int fp = FramePlane(k);
      if (!p.buffer || !p.pitch || !g_frame->data[fp] || (n == 1 && p.buffer == planes[k].buffer))
        continue;
      const bool luma = k == 0 || k == 3;
      const uint32_t fw = uint32_t(luma ? g_frame->width : (g_frame->width + 1) / 2);
      const uint32_t fh = uint32_t(luma ? g_frame->height : (g_frame->height + 1) / 2);
      const uint32_t w = std::min(fw, std::min(p.width, p.pitch)), h = std::min(fh, p.height);
      for (uint32_t y = 0; y < h; ++y)
        std::memcpy(base + p.buffer + size_t(y) * p.pitch, g_frame->data[fp] + size_t(y) * g_frame->linesize[fp], w);
      rex::memory::MarkStoreCardsAt(base, p.buffer, p.pitch * h);
    }
  }
  if (mode == 2)
    Compare(base, planes, guest, g_frame, frame_num);
  av_frame_unref(g_frame);
  ctx.r3.u64 = mode == 2 ? guest_result : 100;

  const uint64_t ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
  g_ns += ns;
  ++g_frames;
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true))
    REXLOG_INFO("[bink] Bink 1 video decoded by FFmpeg (mf2_bink_ffmpeg {}): the first movie {}x{}, flags {:08X}, "
                "frame buffers {}x{} and {}x{}, mask plane {}",
                mode, width, height, flags, planes[0].width, planes[0].height, planes[1].width, planes[1].height,
                mask ? "given" : "none");
  if (REXCVAR_GET(log_diagnostics) && g_frames % 600 == 0)
    REXLOG_INFO("[bink] {} frames by FFmpeg, {:.2f} ms a frame on average", g_frames, double(g_ns) / 1e6 / double(g_frames));
}
