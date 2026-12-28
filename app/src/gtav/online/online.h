#pragma once

#include <atomic>

namespace gtav::online {

inline std::atomic<bool> g_now{false};

inline bool Now() { return g_now.load(std::memory_order_relaxed); }

}  // namespace gtav::online

#if GTAV_ONLINE

#include "online_menu.h"

namespace gtav::online {

void Install();
void ShowNetwork(bool shown);
void TickInPause(PPCContext& ctx, uint8_t* base);
bool MayEnter(PPCContext& ctx, uint8_t* base);

}  // namespace gtav::online

#define GTAV_ONLINE_INSTALL() gtav::online::Install()
#else
#define GTAV_ONLINE_INSTALL() static_cast<void>(0)
#endif
