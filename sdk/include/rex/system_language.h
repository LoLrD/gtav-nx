#pragma once

#include <cstdint>
#include <string_view>

namespace rex {

uint32_t XLanguageFromCode(std::string_view code);
uint32_t SystemLanguage();
uint32_t UserLanguage();

}  // namespace rex
