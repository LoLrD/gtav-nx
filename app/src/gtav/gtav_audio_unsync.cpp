#include "game_menu.h"
#include "gtav_frame_log.h"
#include "gtav_gyro.h"
#include "gtav_script_call.h"
#include "gtav_settings.h"
#include "gtav_thread_roles.h"
#include "gtav_work_budgets.h"
#include "menu/game_menu.h"
#include "renut_engine/perf/frame_stats.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/platform.h>
#include <rex/ppc.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iterator>
#include <mutex>
#include <unordered_map>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_audio_unsync_at_30, false, "GTAV",
                    "Set the game's own no-audio-sync byte (83D0D4CD) each frame: the audio update (sub_831D8A68) "
                    "then stops polling for the audio engine's next 16 ms frame, which held every frame to 32 or "
                    "48 ms and to the audio engine's pace. The game's 30 fps limiter stays. Above 30 fps it is always set");
REXCVAR_DEFINE_BOOL(gtav_above_30, true, "GTAV",
                    "With frame_cap above 30 or Off and no frame generation: the physics of a frame advance by its own "
                    "time (near 60 fps every other frame advanced twice, cars drove about 50 % faster), the game's and "
                    "the scripts' clocks keep the parts of a millisecond they dropped, the radar's zoom moves, and flags, "
                    "clothes, ropes and gusts of wind keep the speed they have at 30 fps. "
                    "false: as the game has them. At 30 fps nothing changes");
REXCVAR_DECLARE(int32_t, gtav_frame_generation);

namespace {

using gtav::script::Load32;
using gtav::script::Store32;

constexpr uint32_t kAudioSyncTimedOut = 0x83D0D4CD;
constexpr uint32_t kAudioPassesAhead = 2;
constexpr uint32_t kFrameRefreshes = 0x8391D9D4;
constexpr uint32_t kGameFrameRefreshes = 2;

constexpr uint32_t kPhysicsSteps = 0x8390639C;
constexpr uint32_t kFrameTime = 0x83DDDC2C;
constexpr uint32_t kOneStepBelow = 0x8208EF98;

constexpr uint32_t kGameClock = 0x83DDDBE8;
constexpr uint32_t kClocks[] = {0x83DDDB40, 0x83DDDBB0, 0x83DDDBCC, kGameClock, 0x83DDDC04, 0x83DDDC20, 0x83DDDC5C, 0x83DDDC7C};
constexpr uint32_t kClockFrames = 4, kClockStep = 12;

constexpr uint32_t kScriptsPaused = 0x83DDD629, kTimersWhilePaused = 0x839C784C;
constexpr uint32_t kTimerA = 28, kTimerB = 32;

constexpr uint32_t kRadarUpdated = 0x839FF0D4;
constexpr uint32_t kRadarStepMs = 25;

constexpr float kGameFrame = 1.0f / 30.0f;
constexpr float kShortestShare = 1.0f / 16.0f;
constexpr float kLeastShift = 1.0f / 32.0f;

constexpr uint32_t kClothState = 32, kClothBody = 36;
constexpr uint32_t kStatePose = 100, kStateKind = 148, kStateVisible = 152;
constexpr uint32_t kPedCloth = 2;
constexpr uint32_t kPedBodyController = 16, kPedBodyDrawn = 136, kWorldBodyController = 20, kWorldBodyModel = 12;
constexpr uint32_t kControllerMeshes = 16, kControllerDetail = 46, kControllerForced = 128, kControllerPose = 131;
constexpr uint32_t kMeshNormals = 80, kMeshVertices = 88, kMeshPinnedCount = 148, kMeshVertexCount = 156, kMeshPinnedBits = 204;
constexpr uint32_t kMeshUnusedFirst = 212, kMeshUnusedLast = 216, kVertexBytes = 16;
constexpr uint32_t kModelVertexBuffers = 0x83993918;
constexpr uint32_t kStackBelowNormals = 256;
constexpr size_t kMeshesKept = 64;
constexpr uint32_t kMeshIdleSteps = 60;

constexpr uint32_t kRopeOrderInPhysics = 2;
constexpr uint32_t kGameFramePhysicsSteps = 2;
constexpr uint32_t kGustChances[] = {264, 360};

struct ShownMesh {
  std::vector<uint8_t> simulated, shown;
  std::vector<float> moved;
  std::deque<std::vector<uint8_t>> normals;
  uint32_t moved_at = 0, normals_at = 0, used_at = 0;
  bool active = false;
};

enum class ClothPass { kGame, kStep, kShow };

struct ClockState {
  uint32_t time, frames;
};

std::atomic<bool> g_cap_lifted{false};
std::atomic<bool> g_above_30{false};
std::atomic<uint32_t> g_script_ms{0};
std::atomic<bool> g_cloth_steps{true};
std::atomic<float> g_frame_share{1.0f};
std::atomic<float> g_since_step{0.0f};
std::atomic<uint32_t> g_cloth_step{0};
std::atomic<uint32_t> g_meshes_shown{0};
std::mutex g_meshes_mutex;
std::unordered_map<uint32_t, ShownMesh> g_meshes;
thread_local ClothPass t_cloth_pass = ClothPass::kGame;

float LoadFloat(const uint8_t* base, uint32_t at) { return std::bit_cast<float>(Load32(base, at)); }
void StoreFloat(uint8_t* base, uint32_t at, float value) { Store32(base, at, std::bit_cast<uint32_t>(value)); }

void StoreChanged(uint8_t* base, uint32_t at, uint32_t value) {
  if (Load32(base, at) != value) Store32(base, at, value);
}

void ApplyFrameCap(uint8_t* base) {
  const bool above = !gtav::settings::CapWithin30() && REXCVAR_GET(gtav_frame_generation) == 0;
  StoreChanged(base, kFrameRefreshes, above ? 0 : kGameFrameRefreshes);
  if (above || REXCVAR_GET(gtav_audio_unsync_at_30)) base[kAudioSyncTimedOut] = 1;
  g_cap_lifted.store(above, std::memory_order_relaxed);
  g_above_30.store(above && REXCVAR_GET(gtav_above_30), std::memory_order_relaxed);
}

void KeepClockFractions(uint8_t* base, const ClockState (&before)[std::size(kClocks)]) {
  static float carried[std::size(kClocks)] = {};
  for (size_t i = 0; i < std::size(kClocks); ++i) {
    const uint32_t clock = kClocks[i], time = Load32(base, clock);
    const float ms = LoadFloat(base, clock + kClockStep) * 1000.0f, whole = std::trunc(ms);
    const bool advanced = Load32(base, clock + kClockFrames) == before[i].frames + 1 && ms > 0.0f && ms < 1000.0f &&
                          time - before[i].time == uint32_t(whole);
    carried[i] = advanced ? carried[i] + (ms - whole) : 0.0f;
    const uint32_t extra = uint32_t(carried[i]);
    carried[i] -= float(extra);
    if (extra) Store32(base, clock, time + extra);
    if (clock == kGameClock) g_script_ms.store(extra, std::memory_order_relaxed);
  }
}

void KeepRadarStep(uint8_t* base) {
  static uint32_t stepped = 0;
  const uint32_t updated = Load32(base, kRadarUpdated);
  if (updated < stepped || updated - stepped > kRadarStepMs) stepped = updated;
  StoreChanged(base, kRadarUpdated, stepped);
}

void PaceCloth(float frame_time) {
  static float due = 0.0f;
  due += frame_time;
  const bool steps = due >= kGameFrame - frame_time / 2.0f;
  if (steps) due = std::min(due - kGameFrame, frame_time / 2.0f);
  g_cloth_steps.store(steps, std::memory_order_relaxed);
  if (steps) g_cloth_step.fetch_add(1, std::memory_order_relaxed);
  g_since_step.store(due / kGameFrame, std::memory_order_relaxed);
  g_frame_share.store(std::clamp(frame_time / kGameFrame, kShortestShare, 1.0f), std::memory_order_relaxed);
}

}  // namespace

namespace gtav {
thread_local bool t_frame_tick = false;
thread_local double t_frame_tick_sleep_ms = 0.0;
}  // namespace gtav

REX_EXTERN(__imp__sub_827B5878);
REX_HOOK_RAW(sub_827B5878) {
  ApplyFrameCap(base);
  gtav::NextFrame();
  gtav::menu::SyncPreferences(base);
  gtav::TickThreadRoles();
  gtav::TickBallast(base);
#if REX_PLATFORM_SWITCH
  gtav::UpdateGyroPause(base);
  blur::SetLsfgPause(blur::kLsfgPauseGameMenu, gtav::menu::PauseMenuOpen(base));
#endif
  gtav::t_frame_tick = true;
  gtav::t_frame_tick_sleep_ms = 0.0;
  __imp__sub_827B5878(ctx, base);
  gtav::t_frame_tick = false;
  if (gtav::t_frame_tick_sleep_ms > 0.0)
    renut::frame_stats::OnGameThreadWait(gtav::t_frame_tick_sleep_ms, 4);
}

REX_EXTERN(__imp__sub_8352BEC8);
REX_HOOK_RAW(sub_8352BEC8) {
  if (!g_above_30.load(std::memory_order_relaxed)) {
    g_script_ms.store(0, std::memory_order_relaxed);
    g_cloth_steps.store(true, std::memory_order_relaxed);
    g_frame_share.store(1.0f, std::memory_order_relaxed);
    g_cloth_step.fetch_add(1, std::memory_order_relaxed);
    __imp__sub_8352BEC8(ctx, base);
    return;
  }
  ClockState before[std::size(kClocks)];
  for (size_t i = 0; i < std::size(kClocks); ++i)
    before[i] = {Load32(base, kClocks[i]), Load32(base, kClocks[i] + kClockFrames)};
  __imp__sub_8352BEC8(ctx, base);
  StoreChanged(base, kPhysicsSteps, LoadFloat(base, kFrameTime) < LoadFloat(base, kOneStepBelow) ? 1 : 2);
  PaceCloth(LoadFloat(base, kFrameTime));
  KeepClockFractions(base, before);
  KeepRadarStep(base);
}

REX_EXTERN(__imp__sub_835243F0);
REX_HOOK_RAW(sub_835243F0) {
  const uint32_t extra = g_script_ms.load(std::memory_order_relaxed);
  if (extra && (!base[kScriptsPaused] || base[kTimersWhilePaused])) {
    const uint32_t thread = ctx.r3.u32;
    for (const uint32_t timer : {kTimerA, kTimerB}) Store32(base, thread + timer, Load32(base, thread + timer) + extra);
  }
  __imp__sub_835243F0(ctx, base);
}

REX_EXTERN(__imp__sub_831B83A0);
REX_HOOK_RAW(sub_831B83A0) {
  if (g_cap_lifted.load(std::memory_order_relaxed) && ctx.r4.u32 >= kAudioPassesAhead)
    ctx.r4.u64 = ctx.r4.u32 - kAudioPassesAhead;
  __imp__sub_831B83A0(ctx, base);
}

REX_EXTERN(sub_831436B8);
REX_EXTERN(sub_83144BE8);
REX_EXTERN(__imp__sub_831471E0);

namespace {

ShownMesh& ShownOf(uint32_t mesh) {
  const uint32_t step = g_cloth_step.load(std::memory_order_relaxed);
  std::lock_guard lock(g_meshes_mutex);
  if (g_meshes.size() >= kMeshesKept)
    std::erase_if(g_meshes, [&](const auto& item) {
      const bool idle = step - item.second.used_at > kMeshIdleSteps;
      if (idle && item.second.active) g_meshes_shown.fetch_sub(1, std::memory_order_relaxed);
      return idle;
    });
  ShownMesh& shown = g_meshes[mesh];
  shown.used_at = step;
  return shown;
}

uint32_t VertexBytes(const uint8_t* base, uint32_t mesh) {
  return kVertexBytes * Load32(base, mesh + kMeshVertexCount);
}

std::vector<uint8_t> Vertices(const uint8_t* base, uint32_t mesh, uint32_t array = kMeshVertices) {
  const uint8_t* vertices = base + Load32(base, mesh + array);
  return {vertices, vertices + VertexBytes(base, mesh)};
}

template <class Body>
void ForFreePlaces(const uint8_t* base, uint32_t mesh, Body&& body) {
  const uint32_t bits = Load32(base, mesh + kMeshPinnedBits);
  const uint32_t first = std::max(Load32(base, mesh + kMeshPinnedCount), Load32(base, mesh + kMeshUnusedFirst));
  const uint32_t end = Load32(base, mesh + kMeshVertexCount) - Load32(base, mesh + kMeshUnusedLast);
  for (uint32_t i = first; i < end; ++i)
    if (!bits || !(Load32(base, bits + 4 * (i / 32)) >> (i % 32) & 1))
      for (uint32_t axis = 0; axis < 3; ++axis) body(4 * i + axis);
}

void HideMesh(uint8_t* base, uint32_t mesh, ShownMesh& shown) {
  if (!shown.active) return;
  uint8_t* vertices = base + Load32(base, mesh + kMeshVertices);
  const size_t bytes = std::min<size_t>(shown.shown.size(), VertexBytes(base, mesh));
  for (size_t at = 0; at < bytes; at += kVertexBytes)
    if (!std::memcmp(vertices + at, shown.shown.data() + at, kVertexBytes))
      std::memcpy(vertices + at, shown.simulated.data() + at, kVertexBytes);
  shown.active = false;
  g_meshes_shown.fetch_sub(1, std::memory_order_relaxed);
}

void KeepMoved(const uint8_t* base, uint32_t mesh, ShownMesh& shown, const std::vector<uint8_t>& before) {
  const uint32_t vertices = Load32(base, mesh + kMeshVertices);
  shown.moved.assign(before.size() / sizeof(float), 0.0f);
  ForFreePlaces(base, mesh, [&](uint32_t i) {
    shown.moved[i] = LoadFloat(base, vertices + 4 * i) - LoadFloat(before.data(), 4 * i);
  });
  shown.moved_at = g_cloth_step.load(std::memory_order_relaxed);
}

void StepMesh(PPCContext& ctx, uint8_t* base, uint32_t mesh, ShownMesh& shown, PPCFunc* simulate) {
  const bool follows = shown.moved_at + 1 == g_cloth_step.load(std::memory_order_relaxed) &&
                       shown.simulated.size() == VertexBytes(base, mesh);
  rex::ppc::CallGuest(simulate, ctx, base);
  KeepMoved(base, mesh, shown, follows ? shown.simulated : Vertices(base, mesh));
  shown.simulated = Vertices(base, mesh);
}

void MoveMesh(uint8_t* base, uint32_t mesh, const ShownMesh& shown) {
  const uint32_t vertices = Load32(base, mesh + kMeshVertices);
  const float since_step = g_since_step.load(std::memory_order_relaxed);
  if (shown.moved_at != g_cloth_step.load(std::memory_order_relaxed)) return;
  ForFreePlaces(base, mesh, [&](uint32_t i) {
    StoreFloat(base, vertices + 4 * i, LoadFloat(base, vertices + 4 * i) + shown.moved[i] * since_step);
  });
}

void ShowMesh(uint8_t* base, uint32_t mesh, ShownMesh& shown) {
  shown.simulated = Vertices(base, mesh);
  MoveMesh(base, mesh, shown);
  shown.shown = Vertices(base, mesh);
  shown.active = true;
  g_meshes_shown.fetch_add(1, std::memory_order_relaxed);
}

void SimulateAndShow(PPCContext& ctx, uint8_t* base, PPCFunc* simulate) {
  const bool above = g_above_30.load(std::memory_order_relaxed);
  if (!above && !g_meshes_shown.load(std::memory_order_relaxed)) {
    rex::ppc::CallGuest(simulate, ctx, base);
    return;
  }
  const uint32_t mesh = ctx.r3.u32;
  ShownMesh& shown = ShownOf(mesh);
  HideMesh(base, mesh, shown);
  if (g_cloth_steps.load(std::memory_order_relaxed)) StepMesh(ctx, base, mesh, shown, simulate);
  if (above) ShowMesh(base, mesh, shown);
}

uint32_t MeshOf(const uint8_t* base, uint32_t controller) {
  return Load32(base, controller + kControllerMeshes + 4 * base[controller + kControllerDetail]);
}

uint32_t WorldMesh(const uint8_t* base, uint32_t instance) {
  return MeshOf(base, Load32(base, Load32(base, instance + kClothBody) + kWorldBodyController));
}

void HideWorldCloth(uint8_t* base, uint32_t instance) {
  if (!g_meshes_shown.load(std::memory_order_relaxed)) return;
  const uint32_t mesh = WorldMesh(base, instance);
  HideMesh(base, mesh, ShownOf(mesh));
}

void KeepNormals(PPCContext& ctx, uint8_t* base, uint32_t instance) {
  const uint32_t body = Load32(base, instance + kClothBody), mesh = WorldMesh(base, instance);
  const uint32_t bytes = VertexBytes(base, mesh), step = g_cloth_step.load(std::memory_order_relaxed);
  const uint64_t stack = ctx.r1.u64;
  const uint32_t normals = (ctx.r1.u32 - bytes) & ~(kStackBelowNormals - 1);
  ctx.r1.u64 = normals - kStackBelowNormals;
  ctx.r3.u64 = Load32(base, body + kWorldBodyController);
  ctx.r4.u64 = normals;
  ctx.r5.u64 = Load32(base, body + kWorldBodyModel);
  __imp__sub_831471E0(ctx, base);
  ctx.r1.u64 = stack;
  ShownMesh& shown = ShownOf(mesh);
  if (shown.normals_at + 1 != step) shown.normals.clear();
  if (shown.normals.size() == Load32(base, kModelVertexBuffers)) shown.normals.pop_front();
  shown.normals.emplace_back(base + normals, base + normals + bytes);
  shown.normals_at = step;
}

bool GiveKeptNormals(uint8_t* base, uint32_t mesh, uint32_t normals) {
  const ShownMesh& shown = ShownOf(mesh);
  if (shown.normals.size() < Load32(base, kModelVertexBuffers) || shown.normals.front().size() != VertexBytes(base, mesh) ||
      shown.normals_at + 1 != g_cloth_step.load(std::memory_order_relaxed))
    return false;
  std::memcpy(base + normals, shown.normals.front().data(), shown.normals.front().size());
  return true;
}

void ShowWorldCloth(PPCContext& ctx, uint8_t* base, uint32_t instance, double step_time, double time_scale) {
  ctx.r3.u64 = Load32(base, instance + kClothBody);
  ctx.f1.f64 = step_time;
  ctx.f2.f64 = time_scale;
  t_cloth_pass = ClothPass::kShow;
  sub_831436B8(ctx, base);
  t_cloth_pass = ClothPass::kGame;
}

void ShowPedCloth(PPCContext& ctx, uint8_t* base, uint32_t body, uint32_t pose) {
  const uint32_t controller = Load32(base, body + kPedBodyController), mesh = MeshOf(base, controller);
  const std::vector<uint8_t> simulated = Vertices(base, mesh), normals = Vertices(base, mesh, kMeshNormals);
  const uint8_t forced = base[controller + kControllerForced], shown_pose = base[controller + kControllerPose];
  ctx.r3.u64 = body;
  ctx.r5.u64 = pose;
  ctx.r7.u64 = 0;
  ctx.f2.f64 = ctx.f1.f64;
  ctx.f1.f64 = 1.0;
  sub_83144BE8(ctx, base);
  std::memcpy(base + Load32(base, mesh + kMeshVertices), simulated.data(), simulated.size());
  std::memcpy(base + Load32(base, mesh + kMeshNormals), normals.data(), normals.size());
  base[controller + kControllerForced] = forced;
  base[controller + kControllerPose] = shown_pose;
}

}  // namespace

REX_EXTERN(__imp__sub_835FADD8);
REX_HOOK_RAW(sub_835FADD8) {
  const uint32_t instance = ctx.r4.u32;
  const uint32_t state = Load32(base, instance + kClothState), body = Load32(base, instance + kClothBody);
  const bool steps = g_cloth_steps.load(std::memory_order_relaxed);
  if (Load32(base, state + kStateKind) == kPedCloth) {
    if (steps)
      __imp__sub_835FADD8(ctx, base);
    else if (base[state + kStateVisible] && base[body + kPedBodyDrawn])
      ShowPedCloth(ctx, base, body, Load32(base, state + kStatePose));
    return;
  }
  HideWorldCloth(base, instance);
  if (!g_above_30.load(std::memory_order_relaxed)) {
    __imp__sub_835FADD8(ctx, base);
    return;
  }
  const double step_time = ctx.f1.f64, time_scale = ctx.f2.f64;
  if (steps) {
    t_cloth_pass = ClothPass::kStep;
    __imp__sub_835FADD8(ctx, base);
    t_cloth_pass = ClothPass::kGame;
  }
  if (!base[state + kStateVisible]) return;
  if (steps) KeepNormals(ctx, base, instance);
  if (!steps || std::abs(g_since_step.load(std::memory_order_relaxed)) > kLeastShift)
    ShowWorldCloth(ctx, base, instance, step_time, time_scale);
}

REX_HOOK_RAW(sub_831471E0) {
  if (t_cloth_pass == ClothPass::kStep && GiveKeptNormals(base, MeshOf(base, ctx.r3.u32), ctx.r4.u32)) return;
  __imp__sub_831471E0(ctx, base);
}

REX_EXTERN(__imp__sub_8341AB08);
REX_HOOK_RAW(sub_8341AB08) {
  const uint32_t mesh = ctx.r3.u32;
  if (t_cloth_pass == ClothPass::kStep) {
    StepMesh(ctx, base, mesh, ShownOf(mesh), __imp__sub_8341AB08);
  } else if (t_cloth_pass == ClothPass::kShow) {
    ShowMesh(base, mesh, ShownOf(mesh));
  } else {
    if (g_meshes_shown.load(std::memory_order_relaxed)) HideMesh(base, mesh, ShownOf(mesh));
    __imp__sub_8341AB08(ctx, base);
  }
}

REX_EXTERN(__imp__sub_8341AC10);
REX_HOOK_RAW(sub_8341AC10) { SimulateAndShow(ctx, base, __imp__sub_8341AC10); }

REX_EXTERN(__imp__sub_8341A968);
REX_HOOK_RAW(sub_8341A968) {
  if (!g_above_30.load(std::memory_order_relaxed)) {
    __imp__sub_8341A968(ctx, base);
    return;
  }
  const uint32_t mesh = ctx.r3.u32;
  ShownMesh& shown = ShownOf(mesh);
  if (g_cloth_steps.load(std::memory_order_relaxed)) {
    const std::vector<uint8_t> before = Vertices(base, mesh);
    __imp__sub_8341A968(ctx, base);
    KeepMoved(base, mesh, shown, before);
  } else {
    MoveMesh(base, mesh, shown);
  }
}

REX_EXTERN(__imp__sub_835FEBA0);
REX_HOOK_RAW(sub_835FEBA0) {
  if (g_above_30.load(std::memory_order_relaxed) && ctx.r5.u32 == kRopeOrderInPhysics)
    ctx.f1.f64 *= double(kGameFramePhysicsSteps) / Load32(base, kPhysicsSteps);
  __imp__sub_835FEBA0(ctx, base);
}

REX_EXTERN(__imp__sub_833D82F8);
REX_HOOK_RAW(sub_833D82F8) {
  const float share = g_frame_share.load(std::memory_order_relaxed);
  if (share == 1.0f) {
    __imp__sub_833D82F8(ctx, base);
    return;
  }
  const uint32_t wind = ctx.r3.u32;
  uint32_t chances[std::size(kGustChances)];
  for (size_t i = 0; i < std::size(kGustChances); ++i) {
    chances[i] = Load32(base, wind + kGustChances[i]);
    const float calm = std::max(1.0f - std::bit_cast<float>(chances[i]) / 100.0f, 0.0f);
    StoreFloat(base, wind + kGustChances[i], 100.0f * (1.0f - std::pow(calm, share)));
  }
  __imp__sub_833D82F8(ctx, base);
  for (size_t i = 0; i < std::size(kGustChances); ++i) Store32(base, wind + kGustChances[i], chances[i]);
}
