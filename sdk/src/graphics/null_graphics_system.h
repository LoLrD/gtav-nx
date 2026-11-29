/**
 * @file        graphics/null_graphics_system.h
 * @brief       A graphics system with no host GPU device (gpu_null)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the root for full license text.
 */

#pragma once

#include <memory>
#include <string>

#include <rex/graphics/graphics_system.h>

namespace rex::graphics {

class NullGraphicsSystem : public GraphicsSystem {
 public:
  std::string name() const override;
  X_STATUS SetupPresentation(::rex::ui::WindowedAppContext* app_context) override;

 protected:
  void CreateProvider(bool with_presentation) override;
  std::unique_ptr<CommandProcessor> CreateCommandProcessor() override;
};

}  // namespace rex::graphics
