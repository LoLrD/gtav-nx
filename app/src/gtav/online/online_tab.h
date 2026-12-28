#pragma once

#include <rex/ppc.h>

#include <cstdint>
#include <string>

namespace gtav::online {

void InstallTab();
void TickTab(PPCContext& ctx, uint8_t* base);
void ShowWindow(const char* title, const std::string& text);

}  // namespace gtav::online
