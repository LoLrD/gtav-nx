#pragma once

#if GTAV_ONLINE

#include <cstdint>
#include <filesystem>

namespace rex::system::xam {

void SetOnlinePlay(bool on);
bool OnlinePlay();
std::filesystem::path OnlineProfilePath();
void LeaveAchievement(uint32_t id);

}  // namespace rex::system::xam

#define REX_ONLINE_PLAY(online, local) (rex::system::xam::OnlinePlay() ? (online) : (local))
#else
#define REX_ONLINE_PLAY(online, local) (local)
#endif
