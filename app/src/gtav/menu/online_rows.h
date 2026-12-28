#pragma once

#include <cstdint>

namespace gtav::menu {

inline constexpr uint32_t kJoinByCodeRow = 1;
inline constexpr uint32_t kInviteFriendRow = 2;

void TidyOnlineRows(uint8_t* base, uint32_t program);

}  // namespace gtav::menu
