/**
 * @file        graphics/null_graphics_system.cpp
 * @brief       A graphics system with no host GPU device (gpu_null)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the root for full license text.
 *
 * For titles that draw with their own renderer (gpu_skip_rendering): the command processor still
 * executes PM4 (registers, fences, interrupts, swaps) and calls the title's rex_skip_rendering_swap
 * at every swap, but no host graphics device is made.
 */

#include "null_graphics_system.h"

#include <rex/cvar.h>
#include <rex/graphics/command_processor.h>

#if !defined(_WIN32) && !defined(__SWITCH__)
#include <dlfcn.h>
#endif
#ifdef _WIN32
#include <windows.h>
#endif

#if !REX_HAS_D3D12 && !REX_HAS_VULKAN
REXCVAR_DEFINE_BOOL(gpu_skip_rendering, true, "GPU",
                    "The title draws the frames with its own renderer (the only mode of a build without a host backend)");
#endif

namespace rex::graphics {

namespace {

using SkipRenderingSwapHook = void (*)(uint64_t swap_index);
#if defined(__SWITCH__)
extern "C" __attribute__((weak)) void rex_skip_rendering_swap(uint64_t swap_index);
#endif

SkipRenderingSwapHook ResolveSkipRenderingSwapHook() {
#ifdef _WIN32
  return reinterpret_cast<SkipRenderingSwapHook>(
      GetProcAddress(GetModuleHandleW(nullptr), "rex_skip_rendering_swap"));
#elif defined(__SWITCH__)
  return &rex_skip_rendering_swap;
#else
  return reinterpret_cast<SkipRenderingSwapHook>(dlsym(RTLD_DEFAULT, "rex_skip_rendering_swap"));
#endif
}

class NullCommandProcessor : public CommandProcessor {
 public:
  NullCommandProcessor(GraphicsSystem* graphics_system, system::KernelState* kernel_state)
      : CommandProcessor(graphics_system, kernel_state) {}

  void IssueSwap(uint32_t, uint32_t, uint32_t) override {
    static const SkipRenderingSwapHook hook = ResolveSkipRenderingSwapHook();
    if (hook) hook(swaps_);
    swaps_++;
  }

 protected:
  bool SetupContext() override { return true; }
  void ShutdownContext() override {}
  Shader* LoadShader(xenos::ShaderType, uint32_t, const uint32_t*, uint32_t) override { return nullptr; }
  bool IssueDraw(xenos::PrimitiveType, uint32_t, IndexBufferInfo*, bool) override { return true; }
  bool IssueCopy() override { return true; }

 private:
  uint64_t swaps_ = 0;
};

}  // namespace

std::string NullGraphicsSystem::name() const { return "Null"; }

X_STATUS NullGraphicsSystem::SetupPresentation(::rex::ui::WindowedAppContext* app_context) {
  app_context_ = app_context;
  return X_STATUS_SUCCESS;
}

void NullGraphicsSystem::CreateProvider(bool) {}

std::unique_ptr<CommandProcessor> NullGraphicsSystem::CreateCommandProcessor() {
  return std::make_unique<NullCommandProcessor>(this, kernel_state_);
}

}  // namespace rex::graphics
