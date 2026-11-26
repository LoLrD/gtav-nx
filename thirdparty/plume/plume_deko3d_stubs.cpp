#include "uam_api.h"

#include <switch.h>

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
