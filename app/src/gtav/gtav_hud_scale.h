#pragma once

#include <cstdint>

struct PPCContext;

namespace gtav::hud {

void ApplyHudScale(uint8_t* base);

constexpr uint32_t kShopSetTextScale = 0x82C812B8u;

enum class ShopDrawNative : uint8_t {
  kNone = 0,
  kDrawSprite,
  kDrawRect,
  kEndText,
  kSetTextScale,
  kSetTextWrap,
};

constexpr bool IsShopScriptHash(uint32_t hash) {
  switch (hash) {
    case 0xF8A3166Bu:  // clothes_shop_sp
    case 0x1DC6B680u:  // carmod_shop
    case 0x1BEB0BF6u:  // gunclub_shop
    case 0xB7895F57u:  // hairdo_shop_sp
    case 0xC0D26565u:  // tattoo_shop
    case 0x80925960u:  // wardrobe_sp
      return true;
    default:
      return false;
  }
}

constexpr ShopDrawNative MatchShopDrawNative(uint32_t guest, uint32_t counts) {
  switch (guest) {
    case 0x82CB5758u: return counts == (11u << 2) ? ShopDrawNative::kDrawSprite : ShopDrawNative::kNone;
    case 0x82CA0778u: return counts == (8u << 2) ? ShopDrawNative::kDrawRect : ShopDrawNative::kNone;
    case 0x82C80688u: return counts == (2u << 2) ? ShopDrawNative::kEndText : ShopDrawNative::kNone;
    case kShopSetTextScale: return counts == (2u << 2) ? ShopDrawNative::kSetTextScale : ShopDrawNative::kNone;
    case 0x82C81350u: return counts == (2u << 2) ? ShopDrawNative::kSetTextWrap : ShopDrawNative::kNone;
    default: return ShopDrawNative::kNone;
  }
}

void ScaleScriptNativeCall(PPCContext& ctx, uint8_t* base, uint32_t program_hash, ShopDrawNative draw, uint32_t pc,
                           const uint8_t* fp, uint8_t* args);

}  // namespace gtav::hud
