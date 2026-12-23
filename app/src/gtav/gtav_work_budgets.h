#pragma once

#include <cstdint>

namespace gtav {

void ApplyWorkBudgets(uint8_t* base);
void NoteDrawDistance(bool reduced);
void NextFrame();
uint64_t FrameIndex();
extern thread_local bool t_frame_tick;
extern thread_local double t_frame_tick_sleep_ms;

}
