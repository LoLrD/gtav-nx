#include "online_peer.h"

#include <rex/logging.h>
#include <rex/system/xam/online_play.h>

#include <atomic>
#include <cstdint>

namespace {

std::atomic<bool> g_online_play{false}, g_network_seen{false};

}  // namespace

namespace rex::system::xam {

void SetOnlinePlay(bool on) {
  g_online_play.store(on, std::memory_order_relaxed);
  if (on) gtav::online::StartPeer();
  else gtav::online::StopPeer();
}

bool OnlinePlay() { return g_online_play.load(std::memory_order_relaxed); }

void SetNetworkSeen(bool seen) { g_network_seen.store(seen, std::memory_order_relaxed); }

bool NetworkSeen() { return g_network_seen.load(std::memory_order_relaxed); }

void LeaveAchievement(uint32_t id) { REXSYS_INFO("[online] achievement {} was not written", id); }

}  // namespace rex::system::xam
