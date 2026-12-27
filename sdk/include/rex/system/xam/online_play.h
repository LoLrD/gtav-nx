#pragma once

#if GTAV_ONLINE

#include <cstdint>
#include <string>

namespace rex::system::xam {

void SetOnlinePlay(bool on);
bool OnlinePlay();
void SetNetworkSeen(bool seen);
bool NetworkSeen();
void LeaveAchievement(uint32_t id);
uint64_t OnlineXuid();
std::string OnlineName();
void HostSession(uint32_t flags, uint8_t* info, const uint8_t* key);
void TakeOverSession(uint32_t user, uint32_t info_address);
uint32_t AcceptedInvite(uint32_t arguments);

}  // namespace rex::system::xam

#define REX_ONLINE_PLAY(online, local) (rex::system::xam::OnlinePlay() ? (online) : (local))
#define REX_NETWORK_SEEN(online, local) (rex::system::xam::NetworkSeen() ? (online) : (local))
#define REX_ONLINE_BUILD(online, local) (online)
#define REX_LOCAL_EXPORT(name, function) REX_HOOK(local##name, function)
#define REX_LOCAL_EXPORT_STUB(name) static_assert(true)
#else
#define REX_ONLINE_PLAY(online, local) (local)
#define REX_NETWORK_SEEN(online, local) (local)
#define REX_ONLINE_BUILD(online, local) (local)
#define REX_LOCAL_EXPORT(name, function) REX_EXPORT(name, function)
#define REX_LOCAL_EXPORT_STUB(name) REX_EXPORT_STUB(name)
#endif
