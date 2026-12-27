#include "online_peer.h"

#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/xam/online_play.h>

#include <atomic>
#include <cstdint>
#include <filesystem>

namespace {

std::atomic<bool> g_online_play{false};

}  // namespace

namespace rex::system::xam {

void SetOnlinePlay(bool on) {
  g_online_play.store(on, std::memory_order_relaxed);
  if (on) gtav::online::StartPeer();
  else gtav::online::StopPeer();
}

bool OnlinePlay() { return g_online_play.load(std::memory_order_relaxed); }

std::filesystem::path OnlineProfilePath() {
  return rex::Runtime::instance()->user_data_root() / "online" / "profile" / "User";
}

void LeaveAchievement(uint32_t id) { REXSYS_INFO("[online] achievement {} was not written", id); }

}  // namespace rex::system::xam
