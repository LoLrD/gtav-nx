#pragma once

#include "seal.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace gtav::online::room_code {

constexpr std::string_view kLetters = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr std::string_view kFormat = "gtavnx room code 1";
constexpr size_t kLength = 10, kShownLength = kLength + 1;

inline char Check(std::string_view secret) {
  return kLetters[seal::Hmac(seal::Of(kFormat), seal::Of(secret))[0] & 31];
}

inline std::string Make() {
  std::array<uint8_t, kLength - 1> random;
  seal::Random(random);
  std::string code;
  for (const uint8_t byte : random) code += kLetters[byte & 31];
  return code + Check(code);
}

inline std::optional<std::string> Read(std::string_view typed) {
  std::string code;
  for (char c : typed) {
    if (c == '-' || c == ' ') continue;
    if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    if (c == 'O') c = '0';
    if (c == 'I' || c == 'L') c = '1';
    if (code.size() == kLength || kLetters.find(c) == std::string_view::npos) return std::nullopt;
    code += c;
  }
  if (code.size() != kLength || Check(std::string_view(code).substr(0, kLength - 1)) != code.back()) return std::nullopt;
  return code;
}

inline std::string Show(std::string_view code) {
  return std::string(code.substr(0, kLength / 2)) + "-" + std::string(code.substr(kLength / 2));
}

}  // namespace gtav::online::room_code
