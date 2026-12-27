#include "../gtav_guest.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/xam/online_play.h>

#include <fmt/format.h>

#include <cstdint>
#include <string>

REXCVAR_DECLARE(bool, gtav_online_log);

REX_EXTERN(__imp__sub_8314EB70);
REX_EXTERN(__imp__sub_8314C2D0);
REX_EXTERN(__imp__sub_831AD740);
REX_EXTERN(__imp__sub_83378D98);
REX_EXTERN(__imp__sub_8336B4B8);
REX_EXTERN(__imp__sub_830CEA20);

namespace {

using namespace gtav::guest;

constexpr uint32_t kRlSession = 2304, kHostId = 4312, kMe = 4176, kLocals = 8380, kOthers = 12876, kFlags = 13712;
constexpr uint32_t kMayMigrate = 24, kPeerInPlayer = 48, kPeerInCandidate = 40;
constexpr uint32_t kTaskSession = 84, kTaskStep = 100, kTaskState = 104, kTaskCandidates = 112, kCandidateBytes = 48;
constexpr uint32_t kTaskCount = 1732, kTaskNow = 1736;

bool Wanted() { return REXCVAR_GET(gtav_online_log) && rex::system::xam::OnlinePlay(); }

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }

std::string Id(uint8_t* base, uint32_t at) { return fmt::format("{:08X}{:08X}", Word(base, at), Word(base, at + 4)); }

std::string Session(uint8_t* base, uint32_t session) {
  return fmt::format("host {}, me {}, session state {}, players here {}, others {}, flags {:02X}", Id(base, session + kHostId),
                     Id(base, session + kMe + kPeerInPlayer), Word(base, session + kRlSession + 8), Word(base, session + kLocals),
                     Word(base, session + kOthers), *Host(base, session + kFlags));
}

}  // namespace

REX_HOOK_RAW(sub_8314EB70) {
  if (!Wanted()) return __imp__sub_8314EB70(ctx, base);
  const uint32_t session = ctx.r3.u32, player = ctx.r4.u32;
  REXLOG_INFO("[online] host trace: player {} goes, number {}; {}; asks first {:08X}", Id(base, player + kPeerInPlayer), int32_t(Word(base, player)),
              Session(base, session), Word(base, session + kMayMigrate));
  __imp__sub_8314EB70(ctx, base);
  REXLOG_INFO("[online] host trace: after that {}", Session(base, session));
}

REX_HOOK_RAW(sub_8314C2D0) {
  if (!Wanted()) return __imp__sub_8314C2D0(ctx, base);
  const uint32_t session = ctx.r3.u32, count = ctx.r5.u32;
  const std::string first = count ? Id(base, ctx.r4.u32 + kPeerInCandidate) : "none";
  __imp__sub_8314C2D0(ctx, base);
  REXLOG_INFO("[online] host trace: change of the host asked, {} candidates, the first {} -> {}; {}", count, first, ctx.r3.u32 & 0xFF,
              Session(base, session));
}

REX_HOOK_RAW(sub_831AD740) {
  if (!Wanted()) return __imp__sub_831AD740(ctx, base);
  const uint32_t task = ctx.r3.u32, session = Word(base, task + kTaskSession);
  __imp__sub_831AD740(ctx, base);
  const uint32_t now = Word(base, task + kTaskNow);
  REXLOG_INFO("[online] host trace: candidate {} of {}, {} -> {}; step {}, state {}; {}", int32_t(now), Word(base, task + kTaskCount),
              Id(base, task + kTaskCandidates + now * kCandidateBytes + kPeerInCandidate), ctx.r3.u32 & 0xFF, int32_t(Word(base, task + kTaskStep)),
              Word(base, task + kTaskState), Session(base, session));
}

REX_HOOK_RAW(sub_83378D98) {
  if (!Wanted()) return __imp__sub_83378D98(ctx, base);
  const uint32_t session = ctx.r3.u32, busy = Word(base, session + 1084), state = Word(base, session + 8);
  const std::string me = Id(base, session + 56), next = Id(base, ctx.r4.u32 + kPeerInCandidate);
  const bool info = ctx.r5.u32 != 0;
  __imp__sub_83378D98(ctx, base);
  REXLOG_INFO("[online] host trace: the session is told, next {}, me {}, info {}, state {}, busy {:08X} -> {}", next, me, info, state, busy,
              ctx.r3.u32 & 0xFF);
}

REX_HOOK_RAW(sub_8336B4B8) {
  if (!Wanted()) return __imp__sub_8336B4B8(ctx, base);
  const uint32_t user = ctx.r5.u32;
  __imp__sub_8336B4B8(ctx, base);
  REXLOG_INFO("[online] host trace: the console is asked for user {} -> {}", int32_t(user), ctx.r3.u32 & 0xFF);
}

REX_HOOK_RAW(sub_830CEA20) {
  if (Wanted()) REXLOG_INFO("[online] host trace: the game gives the session up, reason {}", ctx.r4.u32);
  __imp__sub_830CEA20(ctx, base);
}
