#pragma once

#if GTAV_ONLINE

namespace gtav::online {

void Install();

}  // namespace gtav::online

#define GTAV_ONLINE_INSTALL() gtav::online::Install()
#else
#define GTAV_ONLINE_INSTALL() static_cast<void>(0)
#endif
