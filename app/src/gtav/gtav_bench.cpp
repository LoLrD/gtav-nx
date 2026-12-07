#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/windowed_app_context.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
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
}
#endif

REX_EXTERN(__imp__sub_82CE9CA8);
REX_EXTERN(sub_82C9C000);
REX_EXTERN(sub_82C9C068);
REX_EXTERN(sub_82C9ADD8);
REX_EXTERN(sub_82C9AF18);
REX_EXTERN(sub_82CE9A20);
REX_EXTERN(sub_82C76758);
REX_EXTERN(sub_82CE8BE8);
REX_EXTERN(sub_82CE8B18);
REX_EXTERN(sub_82CEBDE8);
REX_EXTERN(sub_82C871C0);
REX_EXTERN(sub_82C76970);
REX_EXTERN(sub_82C76A08);
REX_EXTERN(sub_82CF0ED8);
REX_EXTERN(sub_82C77D10);
REX_EXTERN(sub_82C77D60);
REX_EXTERN(sub_82CF0CC0);
REX_EXTERN(sub_82CF0A90);
REX_EXTERN(sub_82D5CBC8);
REX_EXTERN(sub_82D4E168);
REX_EXTERN(sub_82D0C3D8);
REX_EXTERN(sub_82D0C510);
REX_EXTERN(sub_82D5E2A8);
REX_EXTERN(sub_82C9C078);
REX_EXTERN(sub_82C82C60);
REX_EXTERN(sub_82CA4EE8);
REX_EXTERN(sub_82C88098);

void GtavWatchCutsceneAudio(const uint8_t* base);

REXCVAR_DEFINE_BOOL(gtav_debug_commands, false, "GTAV",
                    "Test hook: <exe>/logs/native_cmd is run on the script thread and deleted");
REXCVAR_DEFINE_STRING(gtav_bench_script, "", "GTAV",
                      "Bench script (needs gtav_debug_commands): lines '[seconds after the player appears] command' "
                      "run like native_cmd, plus wait <s>, settle <max s>, mark <name>, quit");

namespace {

constexpr uint32_t kScriptThreads = 0x83DDD928;

uint32_t Load32(uint8_t* base, uint32_t a) {
  const uint8_t* p = base + a;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

void Store32(uint8_t* base, uint32_t a, uint32_t v) {
  uint8_t* p = base + a;
  p[0] = uint8_t(v >> 24), p[1] = uint8_t(v >> 16), p[2] = uint8_t(v >> 8), p[3] = uint8_t(v);
}

using Handler = void (*)(PPCContext&, uint8_t*);

uint32_t Call(PPCContext& ctx, uint8_t* base, Handler fn, std::initializer_list<uint32_t> args,
              uint32_t* vector_out = nullptr) {
  const PPCContext saved = ctx;
  const uint32_t sp = (ctx.r1.u32 - 512) & ~15u;
  const uint32_t call = sp + 256, argv = sp + 288, result = sp + 352;
  Store32(base, call + 0, result);
  Store32(base, call + 4, uint32_t(args.size()));
  Store32(base, call + 8, argv);
  uint32_t i = 0;
  for (uint32_t a : args) Store32(base, argv + 4 * i++, a);
  Store32(base, result, 0);
  ctx.r1.u32 = sp;
  ctx.r3.u64 = call;
  fn(ctx, base);
  const uint32_t r = Load32(base, result);
  if (vector_out)
    for (int k = 0; k < 3; ++k) vector_out[k] = Load32(base, result + 4 * k);
  ctx = saved;
  return r;
}

uint32_t ScratchString(PPCContext& ctx, uint8_t* base, const std::string& text) {
  const uint32_t at = ((ctx.r1.u32 - 512) & ~15u) + 400;
  const size_t n = std::min<size_t>(text.size(), 100);
  std::memcpy(base + at, text.data(), n);
  base[at + n] = 0;
  return at;
}

uint32_t F(float v) { return std::bit_cast<uint32_t>(v); }

constexpr uint32_t Joaat(std::string_view s) {
  uint32_t h = 0;
  for (char c : s) {
    h += uint8_t(c >= 'A' && c <= 'Z' ? c + 32 : c);
    h += h << 10;
    h ^= h >> 6;
  }
  h += h << 3;
  h ^= h >> 11;
  h += h << 15;
  return h;
}

struct PendingVehicle {
  uint32_t model = 0;
  std::chrono::steady_clock::time_point until;
};
PendingVehicle g_vehicle;

std::filesystem::path CommandPath() { return rex::filesystem::GetExecutableFolder() / "logs" / "native_cmd"; }

void QuitNow() {
  rex::Runtime* runtime = rex::Runtime::instance();
  if (runtime->kernel_state()) runtime->kernel_state()->TerminateTitle();
  REXLOG_INFO("[bench] quit");
  rex::FlushLogging();
  std::fflush(nullptr);
#if REX_PLATFORM_SWITCH
  __nx_applet_exit_mode = 1;
  __libnx_exit(0);
#else
  std::_Exit(0);
#endif
}

struct BenchScript {
  bool loaded = false;
  std::vector<std::pair<double, std::string>> lines;
  size_t next = 0;
  std::chrono::steady_clock::time_point t0, resume, settle_until, settle_check;
  bool settling = false;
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

std::string BenchStep(PPCContext& ctx, uint8_t* base, std::chrono::steady_clock::time_point now) {
  auto& b = g_bench;
  if (!b.loaded) LoadBench(now);
  if (now < b.resume) return {};
  if (b.settling) {
    if (now < b.settle_check) return {};
    b.settle_check = now + std::chrono::seconds(1);
    const uint32_t requests = Call(ctx, base, sub_82CF0ED8, {});
    b.settle_quiet = requests ? 0 : b.settle_quiet + 1;
    if (b.settle_quiet < 3 && now < b.settle_until) return {};
    b.settling = false;
    REXLOG_INFO("[bench] settled ({} streaming requests)", requests);
  }
  if (g_vehicle.model) return {};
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
  } else if (word == "settle") {
    b.settling = true;
    b.settle_quiet = 0;
    b.settle_check = now;
    b.settle_until = now + std::chrono::seconds(std::max(1, std::atoi(arg.c_str())));
  } else if (word == "mark") {
    REXLOG_INFO("[bench] MARK {}", arg);
  } else if (word == "quit") {
    if (auto* app = rex::Runtime::instance()->app_context()) app->CallInUIThread([] { QuitNow(); });
  } else {
    return text;
  }
  return {};
}

void ForEachScriptThread(uint8_t* base, const std::string& name, const auto& fn) {
  const uint32_t table = Load32(base, kScriptThreads), count = Load32(base, kScriptThreads + 4) >> 16;
  for (uint32_t i = 0; i < count && i < 512; ++i) {
    const uint32_t t = Load32(base, table + 4 * i);
    if (!t || !Load32(base, t + 4)) continue;
    std::string thread_name;
    for (uint32_t o = 0; o < 63 && base[t + 0x68 + o]; ++o) thread_name += char(base[t + 0x68 + o]);
    if (thread_name == name) fn(Load32(base, t + 4));
  }
}

void RunCommand(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line) {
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
  } else if (cmd == "weather") {
    std::string name;
    in >> name;
    Call(ctx, base, sub_82C871C0, {ScratchString(ctx, base, name)});
    REXLOG_INFO("[controls] weather {}", name);
  } else if (cmd == "time") {
    uint32_t hour = 0;
    in >> hour;
    Call(ctx, base, sub_82C77D10, {hour, 0u, 0u});
    Call(ctx, base, sub_82C77D60, {1u});
    REXLOG_INFO("[controls] time {}", hour);
  } else if (cmd == "vehicle") {
    std::string name;
    in >> name;
    g_vehicle = {Joaat(name), std::chrono::steady_clock::now() + std::chrono::seconds(15)};
    Call(ctx, base, sub_82CF0CC0, {g_vehicle.model});
    REXLOG_INFO("[controls] vehicle {}: requested", name);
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
  } else {
    REXLOG_WARN("[controls] unknown command: {}", line);
  }
}

void SpawnPendingVehicle(PPCContext& ctx, uint8_t* base, uint32_t ped, std::chrono::steady_clock::time_point now) {
  if (!g_vehicle.model) return;
  if (!(Call(ctx, base, sub_82CF0A90, {g_vehicle.model}) & 0xFF)) {
    if (now < g_vehicle.until) {
      Call(ctx, base, sub_82CF0CC0, {g_vehicle.model});
      return;
    }
    REXLOG_WARN("[controls] vehicle: model not loaded");
    g_vehicle.model = 0;
    return;
  }
  uint32_t xyz[3];
  Call(ctx, base, sub_82C9ADD8, {ped, 1}, xyz);
  const uint32_t heading = Call(ctx, base, sub_82C9AF18, {ped});
  const uint32_t vehicle = Call(ctx, base, sub_82D5CBC8,
                                {g_vehicle.model, xyz[0], xyz[1], F(std::bit_cast<float>(xyz[2]) + 0.5f), heading, 1, 1});
  if (vehicle) {
    Call(ctx, base, sub_82D4E168, {vehicle});
    Call(ctx, base, sub_82D0C3D8, {ped, vehicle, uint32_t(-1)});
  }
  REXLOG_INFO("[controls] vehicle {:08X}", vehicle);
  g_vehicle.model = 0;
}

std::atomic<bool> g_busy{false};
std::chrono::steady_clock::time_point g_next_check{};

}  // namespace

REX_HOOK_RAW(sub_82CE9CA8) {
  const uint32_t call = ctx.r3.u32;
  __imp__sub_82CE9CA8(ctx, base);
  const auto now = std::chrono::steady_clock::now();
  if (now < g_next_check || g_busy.exchange(true)) return;
  GtavWatchCutsceneAudio(base);
  g_next_check = now + std::chrono::milliseconds(30);
  const uint32_t ped = Load32(base, Load32(base, call));
  static bool logged = false;
  if (!logged) {
    logged = true;
    REXLOG_INFO("[controls] player ped {:08X}: layout active", ped);
  }
  if (ped && REXCVAR_GET(gtav_debug_commands)) {
    std::string line = TakeDebugCommand(now);
    if (line.empty() && !REXCVAR_GET(gtav_bench_script).empty()) line = BenchStep(ctx, base, now);
    if (!line.empty()) RunCommand(ctx, base, ped, line);
    SpawnPendingVehicle(ctx, base, ped, now);
  }
  g_busy = false;
}
