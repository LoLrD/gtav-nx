#pragma once

#include <rex/ppc.h>

#include <cstdint>

namespace gtav {

void ApplyWorkBudgets(PPCContext& ctx, uint8_t* base);
bool CutsceneFullDetail(const uint8_t* base);
void NoteDrawDistance(bool reduced);
void NextFrame();
uint64_t FrameIndex();

}
