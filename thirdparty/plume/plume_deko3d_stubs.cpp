#include "uam_api.h"

#include <switch.h>

#include <atomic>
#include <cstdint>

extern "C" {
void (*RexSwitchNvRetryLogHook)(const char *line) = nullptr;
void RexSwitchPerfPresentQuiesce(NWindow *) {}
}

namespace uam {

void init(bool) {}
void shutdown() {}
Result compile(Stage, const char *) {
    Result r;
    r.log = "uam is not linked: only precompiled DKSH";
    return r;
}
Result compileFast(Stage stage, const char *glsl) { return compile(stage, glsl); }
void setBanjoFlags(unsigned) {}

}

namespace plume {

std::atomic<uint32_t> g_statRenderPasses, g_statBarriers, g_statLoadClears, g_statClearsInPass, g_statClearsPartial;
std::atomic<uint64_t> g_statDeviceMemoryAllocs, g_statDeviceMemoryFrees, g_statDeviceMemoryBytes;
bool g_exactBarrierStages = false;
bool g_clearLoadOps = false;
bool g_colorInputAttachments = false;
uint64_t g_preferredBlockSize = 0;
uint64_t g_heapSizeOverride = 0;
double g_timestampScale = 1.0;

}
