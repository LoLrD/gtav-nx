#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace gtav::online::seal {

using Bytes = std::vector<uint8_t>;
using View = std::span<const uint8_t>;
using Key = std::array<uint8_t, 32>;
using Nonce = std::array<uint8_t, 12>;

constexpr size_t kTagBytes = 16;

Key Sha256(View data);
Key Hmac(View key, View data);
Bytes Scrypt(View password, View salt, uint32_t cost, uint32_t block, size_t size);
Key Derive(const Key& root, std::string_view what, View context = {});
Bytes Close(const Key& key, const Nonce& nonce, View open_part, View plain);
std::optional<Bytes> Open(const Key& key, const Nonce& nonce, View open_part, View sealed);
void Random(std::span<uint8_t> out);
bool RandomIsReal();

inline View Of(std::string_view text) { return {reinterpret_cast<const uint8_t*>(text.data()), text.size()}; }

}  // namespace gtav::online::seal
