#pragma once

#include <rex/ppc/context.h>

#include <cstdint>

namespace gtav {

void WaitForTask(PPCContext& ctx, uint8_t* base);
void WaitForTasks(PPCContext& ctx, uint8_t* base);

}  // namespace gtav
