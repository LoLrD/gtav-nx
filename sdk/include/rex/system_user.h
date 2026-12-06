#pragma once

#include <string>
#include <string_view>

namespace rex {

std::string GamerName(std::string_view nickname);
std::string SystemUserName();

}  // namespace rex
