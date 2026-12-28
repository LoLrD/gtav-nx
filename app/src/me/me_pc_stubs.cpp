// banjo-nx - PC build only: the Switch profiler counters the renderer reports to (sdk/src/ui/switch_perf.cpp on the
// Switch) have nothing to feed on PC.
#include <cstdint>

extern "C" void RexSwitchPerfCount(unsigned) {}
extern "C" unsigned long long RexSwitchPerfRead(unsigned) { return 0; }
extern "C" void RexSwitchThreadTimes(void (*)(void*, unsigned long long, const char*, double), void*) {}
extern "C" void RexSwitchPerfHitch(uint64_t, uint64_t) {}
extern "C" bool RexSwitchPerfStacksActive(void) { return false; }
