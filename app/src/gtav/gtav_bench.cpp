#include "gtav_cheat_menu.h"
#include "gtav_cheats.h"
#include "gtav_density.h"
#include "gtav_work_budgets.h"
#include "gtav_gyro.h"
#include "gtav_ifruit.h"
#include "gtav_script_call.h"
#include "mods/gtav_mods.h"
#include "native/nfsmw_nativo_captura.h"
#include "online/online.h"
#include "renut_engine/gpu/backend/captures_archive.h"
#include "renut_engine/gpu/backend/lsfg_status.h"
#include "renut_engine/perf/frame_stats.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/ui/windowed_app_context.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if REX_PLATFORM_SWITCH
extern "C" {
#include <switch/types.h>
extern u32 __nx_applet_exit_mode;
NX_NORETURN void __libnx_exit(int rc);
void RexSwitchPerfStopReports(void);
}
#endif

extern "C" unsigned long long RexSwitchPerfRead(unsigned id);
extern "C" void RexSwitchThreadTimes(void (*take)(void* to, unsigned long long thread, const char* name, double ms), void* to);

REX_EXTERN(__imp__sub_82CE9CA8);
REX_EXTERN(__imp__sub_82CE3F60);
REX_EXTERN(__imp__sub_82CE3FF0);
REX_EXTERN(__imp__sub_82CE41B0);
REX_EXTERN(__imp__sub_82CE41F8);
REX_EXTERN(sub_82C9C000);
REX_EXTERN(sub_82C9C068);
REX_EXTERN(sub_82C9ADD8);
REX_EXTERN(sub_82C9AF18);
REX_EXTERN(sub_82CE9A20);
REX_EXTERN(sub_82C76758);
REX_EXTERN(sub_82CE8BE8);
REX_EXTERN(sub_82CE8B18);
REX_EXTERN(sub_82CEBDE8);
REX_EXTERN(sub_82C76970);
REX_EXTERN(sub_82C76A08);
REX_EXTERN(sub_82C76EB0);
REX_EXTERN(sub_82CF0ED8);
REX_EXTERN(sub_82C77D10);
REX_EXTERN(sub_82C77D60);
REX_EXTERN(sub_82CF0CC0);
REX_EXTERN(sub_82CF0A90);
REX_EXTERN(sub_82D0C3D8);
REX_EXTERN(sub_82D0C510);
REX_EXTERN(sub_82D4FD50);
REX_EXTERN(sub_82D4F0F8);
REX_EXTERN(sub_82D4E848);
REX_EXTERN(sub_82D4FCB8);
REX_EXTERN(sub_82D4E830);
REX_EXTERN(sub_82D5E2A8);
REX_EXTERN(sub_82D2FE40);
REX_EXTERN(sub_82C9C078);
REX_EXTERN(sub_82C82C60);
REX_EXTERN(sub_82CA4EE8);
REX_EXTERN(sub_82C88098);
REX_EXTERN(sub_82CF9418);
REX_EXTERN(sub_82CD3960);
REX_EXTERN(sub_82D2DCD0);
REX_EXTERN(sub_82CF0E40);
REX_EXTERN(sub_82D1AA58);
REX_EXTERN(sub_82C86EE8);
REX_EXTERN(sub_82C88B98);
REX_EXTERN(sub_82D1FEC8);
REX_EXTERN(sub_82D5C0C8);
REX_EXTERN(sub_82D5BFD0);
REX_EXTERN(sub_82D5C080);
REX_EXTERN(sub_82D574F8);
REX_EXTERN(sub_82D5F218);
REX_EXTERN(sub_82C728A8);
REX_EXTERN(sub_82C67E80);
REX_EXTERN(sub_82C67E90);
REX_EXTERN(sub_82CE8710);
REX_EXTERN(sub_82CF0AE0);
REX_EXTERN(sub_82D28BB8);
REX_EXTERN(sub_82D28BD8);
REX_EXTERN(sub_83527850);
REX_EXTERN(sub_82D28BC8);
REX_EXTERN(sub_82D117C0);
REX_EXTERN(sub_82CE6F58);
REX_EXTERN(sub_82C71F80);
REX_EXTERN(sub_82D50D58);
REX_EXTERN(sub_82CAD958);
REX_EXTERN(sub_82D1CD90);
REX_EXTERN(sub_82D0DDF0);
REX_EXTERN(sub_82D5A428);
REX_EXTERN(sub_82D3D3C0);
REX_EXTERN(sub_82D21338);
REX_EXTERN(sub_82CD7868);
REX_EXTERN(sub_82CF18E0);
REX_EXTERN(sub_82CF1830);
REX_EXTERN(sub_82CF1818);
REX_EXTERN(sub_82CF1930);
REX_EXTERN(sub_82C83480);
REX_EXTERN(sub_82C835D8);
REX_EXTERN(sub_82C828C0);
REX_EXTERN(sub_82C82560);
REX_EXTERN(sub_82C86F70);
REX_EXTERN(sub_82CEA0B0);
REX_EXTERN(sub_82CE8C10);
REX_EXTERN(sub_82D0BF30);
REX_EXTERN(sub_82D11650);
REX_EXTERN(sub_82D11610);
REX_EXTERN(sub_82D0E068);
REX_EXTERN(sub_82D1CC70);
REX_EXTERN(sub_82CB2690);
REX_EXTERN(sub_82D31E28);
REX_EXTERN(sub_82C9B7D0);
REX_EXTERN(sub_82C7B728);
REX_EXTERN(sub_82D0DB88);
REX_EXTERN(sub_82C9AF98);
REX_EXTERN(sub_82C9B270);
REX_EXTERN(sub_82CE8B28);
REX_EXTERN(sub_82CE9928);
REX_EXTERN(sub_82D0C470);

void BlurSetFrameCapLive(int fps);
void GtavWatchCutsceneAudio(const uint8_t* base);

REXCVAR_DEFINE_BOOL(gtav_debug_commands, false, "GTAV",
                    "Test hook: <exe>/logs/native_cmd is run on the script thread and deleted");
REXCVAR_DEFINE_STRING(gtav_bench_script, "", "GTAV",
                      "Bench script (needs gtav_debug_commands): lines '[seconds after the player appears] command' "
                      "run like native_cmd, plus wait <s>, wait_clips (until every clip asked for is written), settle <max s>, "
                      "mark <name>, quit");

namespace gtav {

void QuitNow() {
  rex::Runtime* runtime = rex::Runtime::instance();
  if (runtime->kernel_state()) runtime->kernel_state()->TerminateTitle();
  REXLOG_INFO("[bench] quit");
  renut::gpu::captures::Finish();
  rex::FlushLogging();
  std::fflush(nullptr);
#if REX_PLATFORM_SWITCH
  RexSwitchPerfStopReports();
  __nx_applet_exit_mode = 1;
  __libnx_exit(0);
#else
  std::_Exit(0);
#endif
}

}  // namespace gtav

namespace {

constexpr uint32_t kFullAuto = 0xC6EE6B4C;
constexpr uint32_t kScriptThreads = 0x83DDD928;
constexpr uint32_t kScriptStacks = 0x83DDDB38;
constexpr uint32_t kScriptProgramVtable = 0x820C98C0;
constexpr uint32_t kScanBlock = 0x10000;
constexpr uint32_t kNearbyMax = 64;
constexpr uint32_t kPedTypeCop = 6;
constexpr uint32_t kPedTypeSwat = 27;
constexpr uint32_t kPedTypeArmy = 29;
constexpr float kFireRadius = 60.0f;

using gtav::script::Call;
using gtav::script::F;
using gtav::script::Joaat;
using gtav::script::Load32;
using gtav::script::Store32;

uint32_t ScratchString(PPCContext& ctx, uint8_t* base, const std::string& text) {
  const uint32_t at = ((ctx.r1.u32 - 512) & ~15u) + 400;
  const size_t n = std::min<size_t>(text.size(), 100);
  std::memcpy(base + at, text.data(), n);
  base[at + n] = 0;
  return at;
}

struct PendingLoads {
  std::string stream, chain_next, model, mission;
  std::vector<std::pair<uint32_t, uint32_t>> mission_statics;
  int stream_tries = 0, mission_tries = 0;
  std::chrono::steady_clock::time_point stream_next{}, stream_stop{}, mission_next{};
};
PendingLoads g_pending;
float g_timescale = 0.0f;
std::vector<uint32_t> g_headshots;

struct PendingPress {
  uint32_t control = 0;
  std::chrono::steady_clock::time_point until{};
};
PendingPress g_press;
std::chrono::steady_clock::time_point g_wheel_until{};
bool g_invincible = false;

void ForcePress(PPCContext& ctx, uint8_t* base, gtav::script::Handler original) {
  const uint32_t call = ctx.r3.u32;
  const uint32_t control = Load32(base, Load32(base, call + 8) + 4);
  rex::ppc::CallGuest(original, ctx, base);
  if (control == g_press.control && std::chrono::steady_clock::now() < g_press.until)
    Store32(base, Load32(base, call), 1);
}

std::filesystem::path LogsPath(const std::string& name) { return rex::filesystem::GetExecutableFolder() / "logs" / name; }

bool GuestReadable(uint32_t a, uint32_t n) {
  auto* heap = rex::system::kernel_memory()->LookupHeap(a);
  return heap && heap->QueryRangeAccess(a, a + n - 1) != rex::memory::PageAccess::kNoAccess;
}

template <class Fn>
void ScanGuest(uint64_t from, Fn&& fn) {
  for (uint64_t a = from; a < 0x100000000ull; a += kScanBlock) {
    if (a >= 0x80000000ull && a < 0x82000000ull) continue;
    if (!GuestReadable(uint32_t(a), kScanBlock)) continue;
    if (!fn(uint32_t(a))) return;
  }
}

std::string ThreadName(const uint8_t* base, uint32_t t) {
  std::string name;
  for (uint32_t o = 0; o < 63 && base[t + 0x68 + o]; ++o) name += char(base[t + 0x68 + o]);
  return name;
}

template <class Fn>
void ForEachScriptThreadObject(uint8_t* base, const Fn& fn) {
  const uint32_t table = Load32(base, kScriptThreads), count = Load32(base, kScriptThreads + 4) >> 16;
  for (uint32_t i = 0; i < count && i < 512; ++i) {
    const uint32_t t = Load32(base, table + 4 * i);
    if (t && Load32(base, t + 4)) fn(t);
  }
}

std::string Words(const uint8_t* base, uint32_t at) {
  std::string words;
  for (uint32_t o = 0; o < 256; o += 4) words += fmt::format(" {:08X}", Load32(base, at + o));
  return words;
}

uint32_t ParseHex(const std::string& text) { return uint32_t(std::strtoul(text.c_str(), nullptr, 16)); }

std::filesystem::path CommandPath() { return rex::filesystem::GetExecutableFolder() / "logs" / "native_cmd"; }

struct BenchScript {
  bool loaded = false;
  std::vector<std::pair<double, std::string>> lines;
  size_t next = 0;
  std::chrono::steady_clock::time_point t0, resume, settle_until, settle_check;
  bool settling = false, clips = false;
  int settle_quiet = 0;
};
BenchScript g_bench;

void LoadBench(std::chrono::steady_clock::time_point now) {
  g_bench.loaded = true;
  g_bench.t0 = g_bench.resume = now;
  std::ifstream in(REXCVAR_GET(gtav_bench_script));
  std::string line;
  while (std::getline(in, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.empty() || line[0] == '#') continue;
    char* end = nullptr;
    const double at = std::strtod(line.c_str(), &end);
    if (end != line.c_str() && *end == ' ')
      g_bench.lines.emplace_back(at, std::string(end + 1));
    else
      g_bench.lines.emplace_back(-1.0, line);
  }
  REXLOG_INFO("[bench] {}: {} lines", REXCVAR_GET(gtav_bench_script), g_bench.lines.size());
}

std::string TakeDebugCommand(std::chrono::steady_clock::time_point now) {
  static std::chrono::steady_clock::time_point next{};
  if (now < next) return {};
  next = now + std::chrono::seconds(1);
  const auto path = CommandPath();
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) return {};
  std::string line;
  std::getline(std::ifstream(path), line);
  std::filesystem::remove(path, ec);
  return line;
}

constexpr unsigned kSoundMissing = 25, kSoundLeft = 72, kSoundLeftKinds = 8;

struct ThreadTime {
  unsigned long long thread;
  std::string name;
  double ms;
};

void LogThreadTimes() {
  std::vector<ThreadTime> times;
  RexSwitchThreadTimes(
      [](void* to, unsigned long long thread, const char* name, double ms) {
        static_cast<std::vector<ThreadTime>*>(to)->push_back({thread, name, ms});
      },
      &times);
  const auto main = std::find_if(times.begin(), times.end(), [](const ThreadTime& t) { return t.name.starts_with("Main XThread"); });
  std::string line;
  for (const ThreadTime& t : times)
    line += fmt::format(" {}={:.3f}", int64_t(t.thread) - (main == times.end() ? 0 : int64_t(main->thread)), t.ms);
  REXLOG_INFO("[controls] cpu{}", line);
}

std::string BenchStep(PPCContext& ctx, uint8_t* base, std::chrono::steady_clock::time_point now) {
  auto& b = g_bench;
  if (!b.loaded) LoadBench(now);
  if (now < b.resume) return {};
  if (b.clips) {
    if (nfsmw::captura::ClipsEnMarcha()) return {};
    b.clips = false;
  }
  if (b.settling) {
    if (now < b.settle_check) return {};
    b.settle_check = now + std::chrono::seconds(1);
    const uint32_t requests = Call(ctx, base, sub_82CF0ED8, {});
    b.settle_quiet = requests ? 0 : b.settle_quiet + 1;
    if (b.settle_quiet < 3 && now < b.settle_until) return {};
    b.settling = false;
    REXLOG_INFO("[bench] settled ({} streaming requests)", requests);
  }
  if (gtav::cheats::Busy()) return {};
  if (b.next >= b.lines.size()) return {};
  const auto& [at, text] = b.lines[b.next];
  if (at >= 0 && now < b.t0 + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                               std::chrono::duration<double>(at)))
    return {};
  b.next++;
  std::istringstream in(text);
  std::string word, arg;
  in >> word >> arg;
  REXLOG_INFO("[bench] {:.1f} s: {}", std::chrono::duration<double>(now - b.t0).count(), text);
  if (word == "wait") {
    b.resume = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                         std::chrono::duration<double>(std::atof(arg.c_str())));
  } else if (word == "wait_clips") {
    b.clips = true;
  } else if (word == "settle") {
    b.settling = true;
    b.settle_quiet = 0;
    b.settle_check = now;
    b.settle_until = now + std::chrono::seconds(std::max(1, std::atoi(arg.c_str())));
  } else if (word == "mark") {
    REXLOG_INFO("[bench] MARK {}", arg);
  } else if (word == "quit") {
    if (auto* app = rex::Runtime::instance()->app_context()) app->CallInUIThread([] { gtav::QuitNow(); });
  } else {
    return text;
  }
  return {};
}

void ForEachScriptThread(uint8_t* base, const std::string& name, const auto& fn) {
  ForEachScriptThreadObject(base, [&](uint32_t t) {
    if (ThreadName(base, t) == name) fn(Load32(base, t + 4));
  });
}

bool HasWeapon(PPCContext& ctx, uint8_t* base, uint32_t ped, uint32_t hash) {
  return Call(ctx, base, sub_82D5C080, {ped, hash, 0}) & 0xFF;
}

void SaveGuestMemory(uint32_t at, uint32_t size) {
  size = std::min<uint32_t>(size, 64u << 20);
  const bool ok = size && GuestReadable(at, size);
  static int dumps = 0;
  const auto file = LogsPath(fmt::format("mem_{:08X}_{}.bin", at, ++dumps));
  if (ok)
    std::ofstream(file, std::ios::binary)
        .write(rex::system::kernel_memory()->TranslateVirtual<const char*>(at), size);
  REXLOG_INFO("[controls] savemem {:08X} {:X}: {}", at, size, ok ? file.string() : "unreadable");
}

void LoadGuestMemory(uint32_t at, const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  const std::vector<char> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  const auto size = uint32_t(std::min<size_t>(bytes.size(), 64u << 20));
  const bool ok = size && GuestReadable(at, size);
  if (ok) std::memcpy(rex::system::kernel_memory()->TranslateVirtual<char*>(at), bytes.data(), size);
  REXLOG_INFO("[controls] loadmem {:08X} {}: {}", at, path, ok ? fmt::format("{:X} bytes", size) : "not written");
}

void FindWord(const uint8_t* base, uint32_t want) {
  std::string hits;
  int found = 0;
  ScanGuest(0x40000000ull, [&](uint32_t a) {
    for (uint32_t o = 0; o < kScanBlock && found < 64; o += 4)
      if (Load32(base, a + o) == want) hits += fmt::format(" {:08X}", a + o), found++;
    return found < 64;
  });
  REXLOG_INFO("[controls] find {:08X} ({}):{}", want, found, hits);
}

void FindText(const uint8_t* base, const std::string& want) {
  std::string hits;
  int found = 0;
  ScanGuest(0x40000000ull, [&](uint32_t a) {
    const uint8_t* begin = base + a;
    const uint8_t* end = begin + kScanBlock;
    for (const uint8_t* it = begin; found < 256;) {
      it = std::search(it, end, want.begin(), want.end());
      if (it == end) break;
      hits += fmt::format(" {:08X}", a + uint32_t(it - begin));
      found++;
      ++it;
    }
    return found < 256;
  });
  REXLOG_INFO("[controls] findtext '{}' ({}):{}", want, found, hits);
}

void DumpScript(const uint8_t* base, const std::string& name) {
  const uint32_t want = Joaat(name);
  uint32_t prog = 0;
  ScanGuest(0xC0000000ull, [&](uint32_t a) {
    for (uint32_t o = 56; o + 4 <= kScanBlock && !prog; o += 4)
      if (Load32(base, a + o) == want && Load32(base, a + o - 56) == kScriptProgramVtable) prog = a + o - 56;
    return !prog;
  });
  if (!prog) {
    REXLOG_INFO("[controls] dumpscript {}: program not found", name);
    return;
  }
  const uint32_t code_pages = Load32(base, prog + 8), code_len = Load32(base, prog + 16);
  const uint32_t statics_count = Load32(base, prog + 24), natives_count = Load32(base, prog + 32);
  const uint32_t statics = Load32(base, prog + 36), natives = Load32(base, prog + 44);
  const uint32_t string_pages = Load32(base, prog + 68), strings_len = Load32(base, prog + 72);
  const auto out_path = LogsPath(fmt::format("script_{:08X}.bin", Load32(base, prog + 56)));
  std::ofstream out(out_path, std::ios::binary);
  const auto put = [&](uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
  const auto pages = [&](uint32_t table, uint32_t len) {
    for (uint32_t off = 0; off < len; off += 0x4000)
      out.write(reinterpret_cast<const char*>(base + Load32(base, table + 4 * (off / 0x4000))),
                std::min<uint32_t>(0x4000, len - off));
  };
  put(code_len), put(natives_count), put(statics_count), put(strings_len);
  pages(code_pages, code_len);
  for (uint32_t i = 0; i < natives_count; ++i) put(Load32(base, natives + 4 * i));
  for (uint32_t i = 0; i < statics_count; ++i) put(Load32(base, statics + 4 * i));
  pages(string_pages, strings_len);
  REXLOG_INFO("[controls] dumpscript {:08X}: code {} natives {} statics {} strings {} -> {}", prog, code_len,
              natives_count, statics_count, strings_len, out_path.string());
}

void LogScriptStacks(const uint8_t* base) {
  const uint32_t table = Load32(base, kScriptStacks), count = Load32(base, kScriptStacks + 4) >> 16;
  std::map<uint32_t, std::pair<int, int>> sizes;
  for (uint32_t i = 0; i < count && i < 4096; ++i) {
    auto& [free_count, total] = sizes[Load32(base, table + 12 * i + 4)];
    total++;
    if (!Load32(base, table + 12 * i)) free_count++;
  }
  std::string line;
  for (const auto& [size, ft] : sizes) line += fmt::format(" {}:{}/{}", size, ft.first, ft.second);
  REXLOG_INFO("[controls] stacks ({} entries, size:free/total):{}", count, line);
}

uint32_t g_nearby_list = 0;

std::vector<uint32_t> Nearby(PPCContext& ctx, uint8_t* base, uint32_t ped, bool vehicles) {
  if (!g_nearby_list) g_nearby_list = rex::system::kernel_memory()->SystemHeapAlloc(4 * (kNearbyMax + 1));
  Store32(base, g_nearby_list, kNearbyMax);
  const uint32_t found = vehicles ? Call(ctx, base, sub_82D11610, {ped, g_nearby_list})
                                  : Call(ctx, base, sub_82D11650, {ped, g_nearby_list, uint32_t(-1)});
  std::vector<uint32_t> list;
  for (uint32_t i = 0; i < std::min(found, kNearbyMax); ++i) list.push_back(Load32(base, g_nearby_list + 4 * (i + 1)));
  return list;
}

uint32_t ScriptStatic(uint8_t* base, const std::string& what) {
  const size_t colon = what.find(':');
  const uint32_t index = uint32_t(std::stoul(what.substr(colon + 1)));
  uint32_t value = 0;
  ForEachScriptThreadObject(base, [&](uint32_t t) {
    if (ThreadName(base, t) == what.substr(0, colon)) value = Load32(base, Load32(base, t + 84) + 4 * index);
  });
  return value;
}

void Census(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  const uint32_t player = Call(ctx, base, sub_82CE9A20, {});
  const std::vector<uint32_t> peds = Nearby(ctx, base, ped, false), vehicles = Nearby(ctx, base, ped, true);
  int police = 0, dead = 0, helicopters = 0, wrecked = 0;
  for (uint32_t p : peds) {
    const uint32_t type = Call(ctx, base, sub_82D0E068, {p});
    police += type == kPedTypeCop || type == kPedTypeSwat || type == kPedTypeArmy;
    dead += Call(ctx, base, sub_82D1CC70, {p, 1}) & 0xFF;
  }
  for (uint32_t v : vehicles) {
    helicopters += Call(ctx, base, sub_82D31E28, {Call(ctx, base, sub_82CB2690, {v})}) & 0xFF;
    wrecked += Call(ctx, base, sub_82C9B7D0, {v}) & 0xFF;
  }
  uint32_t xyz[3];
  Call(ctx, base, sub_82C9ADD8, {ped, 1}, xyz);
  const uint32_t vehicle = (Call(ctx, base, sub_82D0BF30, {ped, 0}) & 0xFF) ? Call(ctx, base, sub_82D0C510, {ped, 0}) : 0;
  REXLOG_INFO("[controls] census: wanted {}, fighting the player {}, people near {} (police {}, dead {}), cars near {} "
              "(helicopters {}, wrecked {}), fires {}, health {}, {} at {:.1f} m/s, dead {}, arrested {}",
              Call(ctx, base, sub_82CE8C10, {player}), Call(ctx, base, sub_82D0DB88, {ped}), peds.size(), police, dead,
              vehicles.size(), helicopters, wrecked,
              Call(ctx, base, sub_82C7B728, {xyz[0], xyz[1], xyz[2], F(kFireRadius)}),
              int32_t(Call(ctx, base, sub_82C9AF98, {ped})), vehicle ? "in a car" : "on foot",
              std::bit_cast<float>(Call(ctx, base, sub_82C9B270, {vehicle ? vehicle : ped})),
              Call(ctx, base, sub_82CE8B28, {player}) & 0xFF, Call(ctx, base, sub_82CE9928, {player, 1}) & 0xFF);
}

void RunCommand(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line) {
  if (gtav::cheats::OffOnline(ctx, base, line) || gtav::cheats::Run(ctx, base, ped, line)) return;
  std::istringstream in(line);
  std::string cmd;
  in >> cmd;
  if (cmd == "pos") {
    uint32_t xyz[3];
    Call(ctx, base, sub_82C9ADD8, {ped, 1}, xyz);
    REXLOG_INFO("[controls] pos {:.1f} {:.1f} {:.1f} heading {:.1f}", std::bit_cast<float>(xyz[0]),
                std::bit_cast<float>(xyz[1]), std::bit_cast<float>(xyz[2]),
                std::bit_cast<float>(Call(ctx, base, sub_82C9AF18, {ped})));
  } else if (cmd == "cam") {
    float heading = 0, pitch = 0;
    in >> heading >> pitch;
    Call(ctx, base, sub_82C76970, {F(heading)});
    Call(ctx, base, sub_82C76A08, {F(pitch), F(1.0f)});
    REXLOG_INFO("[controls] cam heading {:.1f} pitch {:.1f}", heading, pitch);
  } else if (cmd == "camview") {
    uint32_t mode = 1;
    in >> mode;
    Call(ctx, base, sub_82C76EB0, {mode});
    REXLOG_INFO("[controls] camview {}", mode);
  } else if (cmd == "tp") {
    float x = 0, y = 0, z = 0, heading = 0;
    in >> x >> y >> z;
    Call(ctx, base, sub_82C9C000, {ped, F(x), F(y), F(z), 0, 0, 0});
    if (in >> heading) Call(ctx, base, sub_82C9C068, {ped, F(heading)});
    REXLOG_INFO("[controls] tp {:.1f} {:.1f} {:.1f}", x, y, z);
  } else if (cmd == "killscript") {
    std::string name;
    in >> name;
    ForEachScriptThread(base, name, [&](uint32_t id) {
      Call(ctx, base, sub_82CEBDE8, {id});
      REXLOG_INFO("[controls] killscript {} thread {}", name, id);
    });
  } else if (cmd == "freeroam") {
    const uint32_t player = Call(ctx, base, sub_82CE9A20, {});
    Call(ctx, base, sub_82C76758, {0});
    Call(ctx, base, sub_82CE8BE8, {player, 1, 0});
    Call(ctx, base, sub_82CE8B18, {player});
    REXLOG_INFO("[controls] freeroam player {}", player);
  } else if (cmd == "time") {
    uint32_t hour = 0;
    in >> hour;
    Call(ctx, base, sub_82C77D10, {hour, 0u, 0u});
    Call(ctx, base, sub_82C77D60, {1u});
    REXLOG_INFO("[controls] time {}", hour);
  } else if (cmd == "walk") {
    float x = 0, y = 0, z = 0, speed = 1.0f;
    in >> x >> y >> z;
    if (float v; in >> v) speed = v;
    Call(ctx, base, sub_82D2FE40, {ped, F(x), F(y), F(z), F(speed), 120000u, F(40000.0f), F(0.0f)});
    REXLOG_INFO("[controls] walk to {:.1f} {:.1f} {:.1f} at {:.1f}", x, y, z, speed);
  } else if (cmd == "autodrive") {
    float x = 0, y = 0, z = 0, speed = 18.0f;
    uint32_t style = 786603u;
    in >> x >> y >> z;
    if (float v; in >> v) speed = v;
    if (uint32_t v; in >> v) style = v;
    const uint32_t vehicle = Call(ctx, base, sub_82D0C510, {ped, 0});
    if (vehicle) Call(ctx, base, sub_82D5E2A8, {ped, vehicle, F(x), F(y), F(z), F(speed), style, F(10.0f)});
    REXLOG_INFO("[controls] autodrive vehicle {:08X} to {:.1f} {:.1f} {:.1f} at {:.1f} m/s, style {}", vehicle, x, y, z,
                speed, style);
  } else if (cmd == "health") {
    uint32_t health = 0;
    in >> health;
    Call(ctx, base, sub_82C9C078, {ped, health});
    REXLOG_INFO("[controls] health {}", health);
  } else if (cmd == "fow") {
    float x = 0, y = 0;
    in >> x >> y;
    REXLOG_INFO("[controls] fow {:.1f} {:.1f}: revealed {}", x, y,
                Call(ctx, base, sub_82C82C60, {F(x), F(y), F(0.0f)}) & 0xFF);
  } else if (cmd == "savemenu") {
    Call(ctx, base, sub_82CA4EE8, {1u});
    REXLOG_INFO("[controls] savemenu");
  } else if (cmd == "autosave") {
    Call(ctx, base, sub_82C88098, {});
    REXLOG_INFO("[controls] autosave");
  } else if (cmd == "set") {
    std::string name, value;
    in >> name >> value;
    REXLOG_INFO("[controls] set {} {}: {}", name, value, rex::cvar::SetFlagByName(name, value));
  } else if (cmd == "cap") {
    std::string cap;
    in >> cap;
    BlurSetFrameCapLive(cap == "game" ? -2 : std::atoi(cap.c_str()));
    REXLOG_INFO("[controls] cap {}", cap);
  } else if (cmd == "clip") {
    std::string name;
    int frames = 0;
    in >> name >> frames;
    nfsmw::captura::PedirClip(name, frames);
    REXLOG_INFO("[controls] clip {} {}", name, frames);
  } else if (cmd == "kill") {
    Call(ctx, base, sub_82C9C078, {ped, 0});
    REXLOG_INFO("[controls] kill");
  } else if (cmd == "weapon") {
    Call(ctx, base, sub_82D5C0C8, {ped, Joaat("WEAPON_CARBINERIFLE"), 9999, 0, 1});
    const char* equipped = nullptr;
    for (const char* w : {"WEAPON_CARBINERIFLE", "WEAPON_ASSAULTRIFLE", "WEAPON_ADVANCEDRIFLE", "WEAPON_SMG",
                          "WEAPON_MICROSMG", "WEAPON_PISTOL", "WEAPON_COMBATPISTOL"}) {
      if (!HasWeapon(ctx, base, ped, Joaat(w))) continue;
      Call(ctx, base, sub_82D5BFD0, {ped, Joaat(w), 1});
      equipped = w;
      break;
    }
    REXLOG_INFO("[controls] weapon: {}", equipped ? equipped : "player has no gun");
  } else if (cmd == "ammo") {
    REXLOG_INFO("[controls] ammo: {}", Call(ctx, base, sub_82D574F8, {ped, Joaat("WEAPON_CARBINERIFLE")}));
  } else if (cmd == "car") {
    uint32_t xyz[3];
    Call(ctx, base, sub_82C9ADD8, {ped, 1}, xyz);
    uint32_t vehicle = 0;
    for (uint32_t flags : {70u, 71u, 127u, 0u}) {
      vehicle = Call(ctx, base, sub_82D5F218, {xyz[0], xyz[1], xyz[2], F(30.0f), 0, flags});
      if (vehicle) break;
    }
    if (vehicle) Call(ctx, base, sub_82D0C3D8, {ped, vehicle, uint32_t(-1)});
    REXLOG_INFO("[controls] car {:08X}", vehicle);
  } else if (cmd == "near") {
    std::string name;
    float radius = 20.0f;
    in >> name;
    if (float v; in >> v) radius = v;
    uint32_t at[3], xyz[3] = {};
    Call(ctx, base, sub_82C9ADD8, {ped, 1}, at);
    const uint32_t object = Call(ctx, base, sub_82CF9418, {at[0], at[1], at[2], F(radius), Joaat(name), 0, 0, 0});
    if (object) Call(ctx, base, sub_82C9ADD8, {object, 1}, xyz);
    REXLOG_INFO("[controls] near {}: object {} at {:.2f} {:.2f} {:.2f} heading {:.1f}", name, object,
                std::bit_cast<float>(xyz[0]), std::bit_cast<float>(xyz[1]), std::bit_cast<float>(xyz[2]),
                object ? std::bit_cast<float>(Call(ctx, base, sub_82C9AF18, {object})) : 0.0f);
  } else if (cmd == "fill") {
    Call(ctx, base, sub_82CD3960, {});
    Call(ctx, base, sub_82D2DCD0, {});
    REXLOG_INFO("[controls] fill population");
  } else if (cmd == "ipl") {
    for (std::string name; in >> name;) {
      Call(ctx, base, sub_82CF0E40, {ScratchString(ctx, base, name)});
      REXLOG_INFO("[controls] ipl {} active {}", name,
                  Call(ctx, base, sub_82D1AA58, {ScratchString(ctx, base, name)}) & 0xFF);
    }
  } else if (cmd == "timescale") {
    in >> g_timescale;
    REXLOG_INFO("[controls] timescale {}", g_timescale);
  } else if (cmd == "pause") {
    uint32_t on = 1;
    in >> on;
    Call(ctx, base, sub_82C88B98, {on});
    REXLOG_INFO("[controls] pause {}", on);
  } else if (cmd == "threads") {
    std::string name;
    in >> name;
    REXLOG_INFO("[controls] threads '{}': {}", name, Call(ctx, base, sub_82D1FEC8, {Joaat(name)}));
  } else if (cmd == "scripts") {
    std::string list;
    ForEachScriptThreadObject(base, [&](uint32_t t) {
      list += fmt::format(" {}:{}/{}/{:X}", Load32(base, t + 4), ThreadName(base, t), Load32(base, t + 12),
                          Load32(base, t + 16));
    });
    REXLOG_INFO("[controls] scripts (id:name/state/ip):{}", list);
  } else if (cmd == "thread") {
    uint32_t id = 0;
    in >> id;
    ForEachScriptThreadObject(base, [&](uint32_t t) {
      if (Load32(base, t + 4) == id) REXLOG_INFO("[controls] thread {} at {:08X}:{}", id, t, Words(base, t));
    });
  } else if (cmd == "static") {
    std::string who, value;
    uint32_t index = 0;
    in >> who >> index >> value;
    ForEachScriptThreadObject(base, [&](uint32_t t) {
      const uint32_t id = Load32(base, t + 4);
      if (std::to_string(id) != who && ThreadName(base, t) != who) return;
      const uint32_t at = Load32(base, t + 84) + 4 * index;
      if (!value.empty()) Store32(base, at, uint32_t(std::stoll(value)));
      REXLOG_INFO("[controls] static {} {}[{}] = {}", ThreadName(base, t), id, index, int32_t(Load32(base, at)));
    });
  } else if (cmd == "timera") {
    std::string who;
    uint32_t ms = 0;
    in >> who >> ms;
    ForEachScriptThreadObject(base, [&](uint32_t t) {
      if (ThreadName(base, t) != who) return;
      Store32(base, t + 28, ms);
      REXLOG_INFO("[controls] timera {} {} = {} ms", who, Load32(base, t + 4), ms);
    });
  } else if (cmd == "stacks") {
    LogScriptStacks(base);
  } else if (cmd == "gpu") {
    const auto gpu = renut::frame_stats::GpuSoFar();
    std::string left;
    for (unsigned i = 0; i < kSoundLeftKinds; ++i) left += fmt::format(" {}", RexSwitchPerfRead(kSoundLeft + i));
    REXLOG_INFO("[controls] gpu {:.3f} ms in {} frames, sound missing {} times, blocks of it left ready 0 to 7:{}", gpu.ms, gpu.frames,
                RexSwitchPerfRead(kSoundMissing), left);
  } else if (cmd == "shown") {
    const auto& shown = renut::gpu::lsfg_status::g_shown;
    REXLOG_INFO("[controls] shown {} images of frame generation, {} real, {:.3f} ms from the frame's end to the display in all", shown.images.load(),
                shown.reals.load(), double(shown.behind_us.load()) / 1e3);
  } else if (cmd == "cpu") {
    LogThreadTimes();
  } else if (cmd == "words") {
    std::string at;
    in >> at;
    REXLOG_INFO("[controls] words {}:{}", at, Words(base, ParseHex(at)));
  } else if (cmd == "savemem" || cmd == "dump") {
    std::string at, size;
    in >> at >> size;
    SaveGuestMemory(at.starts_with('@') ? Load32(base, ParseHex(at.substr(1))) : ParseHex(at), ParseHex(size));
  } else if (cmd == "loadmem") {
    std::string at, path;
    in >> at >> path;
    LoadGuestMemory(at.starts_with('@') ? Load32(base, ParseHex(at.substr(1))) : ParseHex(at), path);
  } else if (cmd == "find") {
    std::string word;
    in >> word;
    FindWord(base, ParseHex(word));
  } else if (cmd == "native") {
    std::string at;
    in >> at;
    const uint32_t address = uint32_t(std::stoul(at, nullptr, 16));
    ::PPCFunc* fn = rex::system::kernel_state()->function_dispatcher()->GetFunction(address);
    std::vector<uint32_t> a;
    for (std::string word; in >> word;) {
      if (word.rfind("s:", 0) == 0)
        a.push_back(ScratchString(ctx, base, word.substr(2)));
      else if (word.rfind("f:", 0) == 0)
        a.push_back(F(std::stof(word.substr(2))));
      else if (word.rfind("st:", 0) == 0)
        a.push_back(ScriptStatic(base, word.substr(3)));
      else
        a.push_back(uint32_t(std::stoll(word, nullptr, 0)));
    }
    a.resize(std::max<size_t>(a.size(), 1));
    uint32_t r = 0;
    if (fn) {
      switch (a.size()) {
        case 1: r = Call(ctx, base, fn, {a[0]}); break;
        case 2: r = Call(ctx, base, fn, {a[0], a[1]}); break;
        case 3: r = Call(ctx, base, fn, {a[0], a[1], a[2]}); break;
        case 4: r = Call(ctx, base, fn, {a[0], a[1], a[2], a[3]}); break;
        default: r = Call(ctx, base, fn, {a[0], a[1], a[2], a[3], a[4]}); break;
      }
    }
    REXLOG_INFO("[controls] native {:08X}: {} -> {:08X}", address, fn ? "called" : "no such function", r);
  } else if (cmd == "findtext") {
    std::string text;
    std::getline(in >> std::ws, text);
    if (!text.empty()) FindText(base, text);
  } else if (cmd == "dumpscript") {
    std::string name;
    in >> name;
    DumpScript(base, name);
  } else if (cmd == "loadscript") {
    std::string name;
    in >> name;
    Call(ctx, base, sub_82D28BB8, {ScratchString(ctx, base, name)});
    REXLOG_INFO("[controls] loadscript {}: loaded {}", name,
                Call(ctx, base, sub_82D28BD8, {ScratchString(ctx, base, name)}) & 0xFF);
  } else if (cmd == "stream" || cmd == "streamchain") {
    g_pending.chain_next.clear();
    in >> g_pending.stream >> g_pending.chain_next;
    g_pending.stream_tries = 0;
    g_pending.stream_stop = {};
  } else if (cmd == "radio") {
    uint32_t station = 0;
    in >> station;
    Call(ctx, base, sub_82C71F80, {station});
    REXLOG_INFO("[controls] radio {}", station);
  } else if (cmd == "horn") {
    uint32_t ms = 1000;
    in >> ms;
    const uint32_t vehicle = Call(ctx, base, sub_82D0C510, {ped, 0});
    if (vehicle) Call(ctx, base, sub_82D50D58, {vehicle, ms, Joaat("HELDDOWN"), 0});
    REXLOG_INFO("[controls] horn {:08X} {} ms", vehicle, ms);
  } else if (cmd == "boom") {
    float distance = 25.0f, size = 0.0f;
    uint32_t type = 0;
    in >> distance >> type;
    if (!(in >> size)) size = 0.0f;
    uint32_t xyz[3];
    Call(ctx, base, sub_82C9ADD8, {ped, 1}, xyz);
    const float heading = std::bit_cast<float>(Call(ctx, base, sub_82C9AF18, {ped})) * 0.0174532925f;
    const float x = std::bit_cast<float>(xyz[0]) - std::sin(heading) * distance;
    const float y = std::bit_cast<float>(xyz[1]) + std::cos(heading) * distance;
    Call(ctx, base, sub_82CAD958, {F(x), F(y), xyz[2], type, F(size), 1, 0, F(0.0f)});
    REXLOG_INFO("[controls] boom {} of size {:.1f} at {:.1f} {:.1f}", type, size, x, y);
  } else if (cmd == "shoot") {
    uint32_t xyz[3];
    Call(ctx, base, sub_82C9ADD8, {ped, 1}, xyz);
    const float heading = std::bit_cast<float>(Call(ctx, base, sub_82C9AF18, {ped})) * 0.0174532925f;
    const float x = std::bit_cast<float>(xyz[0]) - std::sin(heading) * 30.0f;
    const float y = std::bit_cast<float>(xyz[1]) + std::cos(heading) * 30.0f;
    uint32_t ms = 0;
    if (in >> ms) {
      Call(ctx, base, sub_82D0DDF0, {ped, kFullAuto});
      Call(ctx, base, sub_82D5A428, {ped, F(x), F(y), xyz[2], ms});
    } else {
      Call(ctx, base, sub_82D1CD90, {ped, F(x), F(y), xyz[2], 1});
    }
    REXLOG_INFO("[controls] shoot at {:.1f} {:.1f} for {} ms", x, y, ms);
  } else if (cmd == "lights") {
    uint32_t state = 2, full = 0;
    in >> state >> full;
    const uint32_t vehicle = Call(ctx, base, sub_82D0C510, {ped, 1});
    if (vehicle) {
      Call(ctx, base, sub_82D4FD50, {vehicle, 1, 1});
      Call(ctx, base, sub_82D4F0F8, {vehicle, state});
      Call(ctx, base, sub_82D4E848, {vehicle, full});
    }
    REXLOG_INFO("[controls] lights vehicle {:08X}: state {}, full beam {}", vehicle, state, full);
  } else if (cmd == "paint") {
    uint32_t primary = 27, secondary = 27;
    in >> primary >> secondary;
    const uint32_t vehicle = Call(ctx, base, sub_82D0C510, {ped, 1});
    if (vehicle) {
      Call(ctx, base, sub_82D4FCB8, {vehicle, F(0.0f)});
      Call(ctx, base, sub_82D4E830, {vehicle, primary, secondary});
    }
    REXLOG_INFO("[controls] paint vehicle {:08X}: clean, colours {} {}", vehicle, primary, secondary);
  } else if (cmd == "leave") {
    Call(ctx, base, sub_82D3D3C0, {ped, 0, 0});
    REXLOG_INFO("[controls] leave");
  } else if (cmd == "headshots") {
    uint32_t count = 0;
    in >> count;
    for (uint32_t id : g_headshots) Call(ctx, base, sub_82CE6F58, {id});
    g_headshots.clear();
    for (uint32_t i = 0; i < count; ++i) g_headshots.push_back(Call(ctx, base, sub_82D117C0, {ped}));
    std::string ids;
    for (uint32_t id : g_headshots) ids += fmt::format(" {}", id);
    REXLOG_INFO("[controls] headshots:{}", ids);
  } else if (cmd == "press") {
    uint32_t ms = 100;
    in >> g_press.control >> ms;
    g_press.until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    REXLOG_INFO("[controls] press {} for {} ms", g_press.control, ms);
  } else if (cmd == "phone") {
    std::string what;
    in >> what;
    if (what == "off") {
      Call(ctx, base, sub_82CD7868, {});
    } else {
      Call(ctx, base, sub_82D21338, {uint32_t(std::atoi(what.c_str()))});
      float x = 0, y = 0, z = 0, scale = 0, rx = 0, ry = 0, rz = 0;
      if (in >> x >> y >> z) Call(ctx, base, sub_82CF18E0, {F(x), F(y), F(z)});
      if (in >> scale) Call(ctx, base, sub_82CF1818, {F(scale)});
      if (in >> rx >> ry >> rz) Call(ctx, base, sub_82CF1830, {F(rx), F(ry), F(rz), 0});
    }
    const uint32_t at = ((ctx.r1.u32 - 512) & ~15u) + 400;
    Call(ctx, base, sub_82CF1930, {at});
    REXLOG_INFO("[controls] phone {}: at {:.2f} {:.2f} {:.2f}", what, std::bit_cast<float>(Load32(base, at)),
                std::bit_cast<float>(Load32(base, at + 4)), std::bit_cast<float>(Load32(base, at + 8)));
  } else if (cmd == "invincible") {
    in >> g_invincible;
    gtav::cheats::SetPlayerInvincible(ctx, base, g_invincible);
    REXLOG_INFO("[controls] invincible {}, past the game's cheat rules", g_invincible);
  } else if (cmd == "wheel") {
    double seconds = 3.0;
    in >> seconds;
    g_wheel_until = std::chrono::steady_clock::now() +
                    std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(seconds));
    REXLOG_INFO("[controls] wheel for {:.1f} s", seconds);
  } else if (cmd == "menu") {
    std::string name;
    in >> name;
    if (name == "off")
      Call(ctx, base, sub_82C835D8, {0});
    else
      Call(ctx, base, sub_82C83480, {Joaat(name), 0, uint32_t(-1)});
    REXLOG_INFO("[controls] menu {}", name);
  } else if (cmd == "key") {
    std::string name;
    in >> name;
    GtavMenuKey(name);
    REXLOG_INFO("[controls] key {}", name);
  } else if (cmd == "setwaypoint") {
    float x = 0, y = 0;
    in >> x >> y;
    Call(ctx, base, sub_82C82560, {F(x), F(y)});
    REXLOG_INFO("[controls] waypoint set at {:.1f} {:.1f}", x, y);
  } else if (cmd == "global") {
    uint32_t index = 0;
    in >> index;
    auto* at = rex::system::kernel_memory()->TranslateVirtual<uint8_t*>(gtav::cheats::GlobalAddress(index));
    if (int64_t value = 0; in >> value) {
      const uint32_t v = uint32_t(value);
      at[0] = uint8_t(v >> 24), at[1] = uint8_t(v >> 16), at[2] = uint8_t(v >> 8), at[3] = uint8_t(v);
    }
    REXLOG_INFO("[controls] global {} = {}", index,
                int32_t(uint32_t(at[0]) << 24 | uint32_t(at[1]) << 16 | uint32_t(at[2]) << 8 | at[3]));
  } else if (cmd == "state") {
    const uint32_t player = Call(ctx, base, sub_82CE9A20, {});
    REXLOG_INFO("[controls] state: mission {}, invincible {}, wanted {}, rpg {}, in vehicle {}",
                Call(ctx, base, sub_82C86F70, {}) & 0xFF, Call(ctx, base, sub_82CEA0B0, {player}) & 0xFF,
                Call(ctx, base, sub_82CE8C10, {player}), HasWeapon(ctx, base, ped, Joaat("WEAPON_RPG")),
                Call(ctx, base, sub_82D0BF30, {ped, 0}) & 0xFF);
  } else if (cmd == "census") {
    Census(ctx, base, ped);
  } else if (cmd == "nodrag") {
    Call(ctx, base, sub_82D0C470, {ped, 0});
    REXLOG_INFO("[controls] nodrag: the player cannot be dragged out of a car");
  } else if (cmd == "model") {
    in >> g_pending.model;
  } else if (cmd == "mission") {
    in >> g_pending.mission;
    g_pending.mission_statics.clear();
    for (std::string set; in >> set;) {
      const size_t eq = set.find('=');
      g_pending.mission_statics.emplace_back(uint32_t(std::stoul(set.substr(0, eq))),
                                             uint32_t(std::stoll(set.substr(eq + 1))));
    }
    g_pending.mission_tries = 0;
  } else {
    REXLOG_WARN("[controls] unknown command: {}", line);
  }
}

void RunPendingStream(PPCContext& ctx, uint8_t* base, std::chrono::steady_clock::time_point now) {
  auto& p = g_pending;
  if (p.stream_stop != std::chrono::steady_clock::time_point{}) {
    if (now < p.stream_stop) return;
    Call(ctx, base, sub_82C67E90, {});
    REXLOG_INFO("[controls] stream {}: stopped", p.stream);
    p.stream_stop = {};
    p.stream.clear();
    return;
  }
  if (now < p.stream_next) return;
  p.stream_next = now + std::chrono::milliseconds(500);
  ++p.stream_tries;
  if (Call(ctx, base, sub_82C728A8, {ScratchString(ctx, base, p.stream), 0}) & 0xFF) {
    Call(ctx, base, sub_82C67E80, {});
    REXLOG_INFO("[controls] stream {}: loaded after {} tries, playing", p.stream, p.stream_tries);
    p.stream_tries = 0;
    if (p.chain_next.empty()) {
      p.stream_stop = now + std::chrono::seconds(3);
      return;
    }
    p.stream = std::exchange(p.chain_next, {});
    p.stream_next = now + std::chrono::seconds(1);
  } else if (p.stream_tries % 10 == 0) {
    REXLOG_INFO("[controls] stream {}: not loaded after {} tries", p.stream, p.stream_tries);
    if (p.stream_tries >= 240) p.stream.clear();
  }
}

void RunPendingModel(PPCContext& ctx, uint8_t* base) {
  const uint32_t hash = Joaat(g_pending.model);
  Call(ctx, base, sub_82CF0CC0, {hash});
  if (!(Call(ctx, base, sub_82CF0A90, {hash}) & 0xFF)) return;
  Call(ctx, base, sub_82CE8710, {Call(ctx, base, sub_82CE9A20, {}), hash});
  Call(ctx, base, sub_82CF0AE0, {hash});
  REXLOG_INFO("[controls] model: player is now {}", g_pending.model);
  g_pending.model.clear();
}

void RunPendingMission(PPCContext& ctx, uint8_t* base, std::chrono::steady_clock::time_point now) {
  auto& p = g_pending;
  if (now < p.mission_next) return;
  p.mission_next = now + std::chrono::milliseconds(500);
  const std::string name = p.mission;
  Call(ctx, base, sub_82D28BB8, {ScratchString(ctx, base, name)});
  if (Call(ctx, base, sub_82D28BD8, {ScratchString(ctx, base, name)}) & 0xFF) {
    uint32_t id = 0, used = 0;
    for (uint32_t stack : {15000u, 21000u, 9300u, 8032u, 6304u, 5000u, 4600u, 4592u}) {
      id = Call(ctx, base, sub_83527850, {ScratchString(ctx, base, name), stack});
      if (id) {
        used = stack;
        break;
      }
    }
    Call(ctx, base, sub_82D28BC8, {ScratchString(ctx, base, name)});
    ForEachScriptThreadObject(base, [&](uint32_t t) {
      if (!id || Load32(base, t + 4) != id) return;
      for (const auto& [index, value] : p.mission_statics) Store32(base, Load32(base, t + 84) + 4 * index, value);
    });
    REXLOG_INFO("[controls] mission '{}': thread {} (stack {}), {} statics set", name, id, used,
                id ? p.mission_statics.size() : 0);
    p.mission.clear();
  } else if (++p.mission_tries > 60) {
    REXLOG_INFO("[controls] mission '{}': script never loaded", name);
    p.mission.clear();
  }
}

void RunPendingLoads(PPCContext& ctx, uint8_t* base, std::chrono::steady_clock::time_point now) {
  if (!g_pending.stream.empty()) RunPendingStream(ctx, base, now);
  if (!g_pending.model.empty()) RunPendingModel(ctx, base);
  if (!g_pending.mission.empty()) RunPendingMission(ctx, base, now);
}

std::atomic<bool> g_busy{false};
std::chrono::steady_clock::time_point g_next_step{};
std::chrono::steady_clock::time_point g_next_check{};

}  // namespace

REX_HOOK_RAW(sub_82CE3F60) { ForcePress(ctx, base, __imp__sub_82CE3F60); }

REX_HOOK_RAW(sub_82CE3FF0) { ForcePress(ctx, base, __imp__sub_82CE3FF0); }

REX_HOOK_RAW(sub_82CE41B0) { ForcePress(ctx, base, __imp__sub_82CE41B0); }

REX_HOOK_RAW(sub_82CE41F8) { ForcePress(ctx, base, __imp__sub_82CE41F8); }

REX_HOOK_RAW(sub_82CE9CA8) {
  const uint32_t call = ctx.r3.u32;
  __imp__sub_82CE9CA8(ctx, base);
  if (gtav::cheats::WearReady() && !g_busy.exchange(true)) {
    gtav::cheats::TickWear(ctx, base, Load32(base, Load32(base, call)));
    g_busy = false;
  }
  if (gtav::mods::Due(base) && !g_busy.exchange(true)) {
    gtav::mods::Run(ctx, base);
    g_busy = false;
  }
  const auto now = std::chrono::steady_clock::now();
  if (now < g_next_step || g_busy.exchange(true)) return;
  g_next_step = now + std::chrono::milliseconds(4);
  gtav::ApplyDensity(ctx, base);
  gtav::ApplyAmbientTraffic(ctx, base);
  gtav::ApplyDrawDistance(ctx, base);
  gtav::HoldShadowSun(ctx, base);
  gtav::ApplyWorkBudgets(base);
  if (g_timescale > 0.0f) Call(ctx, base, sub_82C86EE8, {F(g_timescale)});
  if (now < g_wheel_until) Call(ctx, base, sub_82C828C0, {1});
  if (now < g_next_check) {
    g_busy = false;
    return;
  }
  GtavWatchCutsceneAudio(base);
  g_next_check = now + std::chrono::milliseconds(30);
  const uint32_t ped = Load32(base, Load32(base, call));
  static bool logged = false;
  if (!logged) {
    logged = true;
    REXLOG_INFO("[controls] player ped {:08X}: layout active", ped);
  }
#if REX_PLATFORM_SWITCH
  if (ped) gtav::UpdateGyroAim(ctx, base);
#endif
  const bool commands = REXCVAR_GET(gtav_debug_commands);
  if (ped) {
    std::string line = GtavMenuCommand();
    if (!line.empty()) {
      const bool waits = gtav::cheats::Waits(ctx, base, ped, line, now);
      if (!waits) GtavDropMenuCommand();
      if (waits || gtav::cheats::Refused(ctx, base, ped, line)) line.clear();
    }
    if (line.empty() && commands) line = TakeDebugCommand(now);
    if (line.empty() && commands && !REXCVAR_GET(gtav_bench_script).empty()) line = BenchStep(ctx, base, now);
    if (!line.empty()) RunCommand(ctx, base, ped, line);
    gtav::cheats::Tick(ctx, base, ped, now);
    gtav::ifruit::Tick(ctx, base);
    if (g_invincible) {
      g_invincible = !gtav::online::Now();
      gtav::cheats::SetPlayerInvincible(ctx, base, g_invincible);
    }
    RunPendingLoads(ctx, base, now);
  }
  g_busy = false;
}
