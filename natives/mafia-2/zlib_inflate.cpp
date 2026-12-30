// From mf2_nx (github.com/recomp-nx/mf2_nx at 03cb099df, GPL-3.0), app/src/cpu/mf2_native_zlib.cpp. Reference code of
// the natives library, not built: see natives/README.md. Port 1163 (2026-12-26). Mafia II (title 545407E6),
// Mafia2_ReleaseDLL.xex of title update 4, XDK 2.0.9328, image at 88000000. zlib 1.2.x by the host's zlib: inflateInit_
// 88DCBE10, inflateInit2_ 88DCBCD8, inflate 88DCBF70, inflateEnd 88DCD7E0 (and an older zlib in Mafia2LoaderLib:
// 8310E688, 8310E528, 8310E698), the guest's z_stream kept up to date. Its two includes of the game's menus and their
// calls are Mafia II's own: leave them out. Match inflate by the function that names 'invalid distance too far back'.

// mf2_nx (2026-12-14): the game's zlib decompression (its SDS archives' blocks) as native zlib (devkitPro's, the
// Switch's libz.a), as another port's native zlib does it.
//
// Mafia2_ReleaseDLL links zlib 1.2.x ("invalid distance too far back", "invalid distances set"; inflateInit2_ checks
// a 56-byte z_stream). Its one user, sub_88DC71A0 (called from sub_88DC7898 and sub_88DC8458), calls:
//   sub_88DCBE10  inflateInit_(strm, version, stream_size)   (mr r6,r5; mr r5,r4; li r4,15; b inflateInit2_)
//   sub_88DCBCD8  inflateInit2_(strm, windowBits, version, stream_size)
//   sub_88DCBF70  inflate(strm, flush)                       (the one that names the errors above)
//   sub_88DCD7E0  inflateEnd(strm)                           (frees state +0x34, the window, then the state)
// Mafia2LoaderLib has two copies of an older zlib (inflate 1,368 bytes, "incorrect header check"). The first,
// inflateInit_ sub_8310E688 (b inflateInit2_ sub_8310E528) and inflate sub_8310E698, used by sub_83109E90 alone (which
// calls nothing else of it; its inflateEnd is called by nobody), is native too: a stream initialised again at the same
// address frees the old one. The second (sub_83247C98 ...) is libpng's, which also calls inflateReset and more of it:
// left as it is.
// Each guest z_stream (big-endian: next_in 0, avail_in 4, total_in 8, next_out 12, avail_out 16, total_out 20, msg 24,
// state 28, zalloc 32, zfree 36, opaque 40, data_type 44, adler 48) gets a native z_stream; inflate runs natively on guest
// memory and the guest's fields are brought up to date after each call (store cards of the output marked). The guest's
// state field holds a marker while the stream is native. The return and flush codes are zlib's since 1.0.
// mf2_native_zlib off: the game's own zlib, as before.
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/xmemory.h>
#include <rex/once.h>  // mf2_nx (2026-12-20): the settings read once without a guard

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>

#include <zlib.h>

#include "cpu/mf2_main_menu.h"  // mf2_nx (2026-12-14): the main menu's DLC button, as it is decompressed
#include "cpu/mf2_switch_controller.h"  // mf2_nx (2026-12-14): the Controls screen's layout, as it is decompressed

REXCVAR_DECLARE(bool, log_diagnostics);
REXCVAR_DEFINE_BOOL(mf2_native_zlib, true, "Game/Enhancements",
                    "The game's zlib decompression (its SDS archives) done by native zlib instead of the game's own "
                    "recompiled zlib")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_EXTERN(__imp__sub_88DCBE10);
REX_EXTERN(__imp__sub_88DCBCD8);
REX_EXTERN(__imp__sub_88DCBF70);
REX_EXTERN(__imp__sub_88DCD7E0);
REX_EXTERN(__imp__sub_8310E688);
REX_EXTERN(__imp__sub_8310E528);
REX_EXTERN(__imp__sub_8310E698);

namespace {

constexpr uint32_t kNext_in = 0, kAvail_in = 4, kTotal_in = 8, kNext_out = 12, kAvail_out = 16, kTotal_out = 20,
                   kMsg = 24, kState = 28, kAdler = 48;
constexpr uint32_t kStateMarker = 0x4E415449u;  // "NATI": the guest's state field while the stream is native

uint32_t Load(uint8_t *base, uint32_t ea) {
  uint32_t v;
  std::memcpy(&v, base + ea, 4);
  return __builtin_bswap32(v);
}
void Store(uint8_t *base, uint32_t ea, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(base + ea, &v, 4);
}

struct Native {
  z_stream z{};
};

std::mutex g_mutex;
std::unordered_map<uint32_t, Native *> g_streams;  // guest z_stream address -> native stream

std::atomic<uint64_t> g_streams_made{0}, g_bytes_in{0}, g_bytes_out{0}, g_ns{0}, g_errors{0};
std::atomic<int64_t> g_last_report{0};

bool On() {
  static std::atomic<int8_t> on_once_{-1};  // mf2_nx (2026-12-20): rex/once.h, no guard
  const bool on = rex::OnceFlag(on_once_, [&] { return bool(REXCVAR_GET(mf2_native_zlib)); });
  return on;
}

int64_t NowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void Report() {
  const int64_t now = NowNs();
  int64_t last = g_last_report.load(std::memory_order_relaxed);
  if (now - last < 30'000'000'000ll || !g_last_report.compare_exchange_strong(last, now))
    return;
  if (!REXCVAR_GET(log_diagnostics))
    return;
  REXLOG_INFO("[zlib] native: {} streams, {:.1f} MB in, {:.1f} MB out, {:.0f} ms inflating, {} errors",
              g_streams_made.load(), double(g_bytes_in.load()) / 1048576.0, double(g_bytes_out.load()) / 1048576.0,
              double(g_ns.load()) / 1e6, g_errors.load());
}

Native *Find(uint32_t strm) {
  std::lock_guard<std::mutex> lock(g_mutex);
  auto it = g_streams.find(strm);
  return it != g_streams.end() ? it->second : nullptr;
}

int32_t Init(uint8_t *base, uint32_t strm, int32_t window_bits, uint32_t version, int32_t stream_size) {
  if (!version || base[version] != '1' || stream_size != 56)
    return Z_VERSION_ERROR;
  if (!strm)
    return Z_STREAM_ERROR;
  Native *n = new Native();
  if (inflateInit2(&n->z, window_bits) != Z_OK) {
    delete n;
    return Z_STREAM_ERROR;
  }
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    Native *&slot = g_streams[strm];
    if (slot) {  // initialised again without an inflateEnd: the old one goes
      inflateEnd(&slot->z);
      delete slot;
    }
    slot = n;
  }
  Store(base, strm + kTotal_in, 0);
  Store(base, strm + kTotal_out, 0);
  Store(base, strm + kMsg, 0);
  Store(base, strm + kState, kStateMarker);
  Store(base, strm + kAdler, 1);
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true))
    REXLOG_INFO("[zlib] the game's decompression is native zlib {} (mf2_native_zlib)", zlibVersion());
  g_streams_made++;
  return Z_OK;
}

int32_t Inflate(uint8_t *base, uint32_t strm, int32_t flush) {
  Native *n = strm ? Find(strm) : nullptr;
  if (!n)
    return Z_STREAM_ERROR;
  z_stream &z = n->z;
  const uint32_t next_in = Load(base, strm + kNext_in), avail_in = Load(base, strm + kAvail_in);
  const uint32_t next_out = Load(base, strm + kNext_out), avail_out = Load(base, strm + kAvail_out);
  z.next_in = avail_in ? base + next_in : reinterpret_cast<Bytef *>(base);
  z.avail_in = avail_in;
  z.next_out = avail_out ? base + next_out : reinterpret_cast<Bytef *>(base);
  z.avail_out = avail_out;
  const int64_t t0 = NowNs();
  const int r = inflate(&z, flush);
  g_ns += uint64_t(NowNs() - t0);
  const uint32_t used_in = avail_in - z.avail_in, made_out = avail_out - z.avail_out;
  const uint32_t total_in = Load(base, strm + kTotal_in), total_out = Load(base, strm + kTotal_out);
  Store(base, strm + kNext_in, next_in + used_in);
  Store(base, strm + kAvail_in, z.avail_in);
  Store(base, strm + kTotal_in, total_in + used_in);
  Store(base, strm + kNext_out, next_out + made_out);
  Store(base, strm + kAvail_out, z.avail_out);
  Store(base, strm + kTotal_out, total_out + made_out);
  Store(base, strm + kAdler, uint32_t(z.adler));
  g_bytes_in += used_in;
  g_bytes_out += made_out;
  rex::memory::MarkStoreCardsAt(base, next_out, made_out);
  if (made_out) {
    mf2::SwitchControllerLayoutPatch(base, strm, next_out, made_out);  // mf2_nx (2026-12-14, mf2_switch_controller)
    mf2::MainMenuPatch(base, next_out, made_out);                      // mf2_nx (2026-12-14, mf2_main_menu_no_dlc)
  }
  if (r < 0 && r != Z_BUF_ERROR && g_errors++ < 8)
    REXLOG_WARN("[zlib] inflate of stream {:08X}: {} ({})", strm, r, z.msg ? z.msg : "");
  Report();
  return r;
}

int32_t End(uint8_t *base, uint32_t strm) {
  Native *n = nullptr;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = strm ? g_streams.find(strm) : g_streams.end();
    if (it == g_streams.end())
      return Z_STREAM_ERROR;
    n = it->second;
    g_streams.erase(it);
  }
  inflateEnd(&n->z);
  delete n;
  Store(base, strm + kState, 0);
  return Z_OK;
}

}  // namespace

// Mafia2_ReleaseDLL's zlib.
extern "C" REX_FUNC(sub_88DCBE10) {  // inflateInit_
  if (!On())
    return __imp__sub_88DCBE10(ctx, base);
  ctx.r3.s64 = Init(base, ctx.r3.u32, 15, ctx.r4.u32, ctx.r5.s32);
}
extern "C" REX_FUNC(sub_88DCBCD8) {  // inflateInit2_
  if (!On())
    return __imp__sub_88DCBCD8(ctx, base);
  ctx.r3.s64 = Init(base, ctx.r3.u32, ctx.r4.s32, ctx.r5.u32, ctx.r6.s32);
}
extern "C" REX_FUNC(sub_88DCBF70) {  // inflate
  if (!On())
    return __imp__sub_88DCBF70(ctx, base);
  ctx.r3.s64 = Inflate(base, ctx.r3.u32, ctx.r4.s32);
}
extern "C" REX_FUNC(sub_88DCD7E0) {  // inflateEnd
  if (!On())
    return __imp__sub_88DCD7E0(ctx, base);
  ctx.r3.s64 = End(base, ctx.r3.u32);
}

// Mafia2LoaderLib's first copy (sub_83109E90's).
extern "C" REX_FUNC(sub_8310E688) {  // inflateInit_
  if (!On())
    return __imp__sub_8310E688(ctx, base);
  ctx.r3.s64 = Init(base, ctx.r3.u32, 15, ctx.r4.u32, ctx.r5.s32);
}
extern "C" REX_FUNC(sub_8310E528) {  // inflateInit2_
  if (!On())
    return __imp__sub_8310E528(ctx, base);
  ctx.r3.s64 = Init(base, ctx.r3.u32, ctx.r4.s32, ctx.r5.u32, ctx.r6.s32);
}
extern "C" REX_FUNC(sub_8310E698) {  // inflate
  if (!On())
    return __imp__sub_8310E698(ctx, base);
  ctx.r3.s64 = Inflate(base, ctx.r3.u32, ctx.r4.s32);
}
