#pragma once

#include <rex/ppc/context.h>

#include <cstdint>

namespace gtav {

bool WaitForOwnTasks(PPCContext& ctx, uint8_t* base, uint32_t count, const uint8_t* tasks);
void LogOwnTasks();

}  // namespace gtav
