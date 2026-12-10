#include "gtav_gyro.h"

#include "gtav_script_call.h"

#include <rex/hook.h>
#include <rex/input/switch/switch_input_driver.h>

REX_EXTERN(sub_82C8FF98);
REX_EXTERN(sub_82C770B0);

namespace gtav {

namespace {
constexpr uint32_t kPauseFlags[] = {0x839F64F1, 0x839F64DB};
}  // namespace

void UpdateGyroAim(PPCContext& ctx, uint8_t* base) {
  rex::input::nx::SetGyroAiming((script::Call(ctx, base, sub_82C8FF98, {}) & 0xFF) ||
                                (script::Call(ctx, base, sub_82C770B0, {}) & 0xFF));
}

void UpdateGyroPause(const uint8_t* base) {
  rex::input::nx::SetGyroPaused(base[kPauseFlags[0]] || base[kPauseFlags[1]]);
}

}  // namespace gtav
