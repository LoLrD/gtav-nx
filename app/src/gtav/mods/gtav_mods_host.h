#pragma once

#include "gtav_mods.h"

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace gtav::mods {

struct Mod {
  std::string id, store;
  std::filesystem::path entry, folder;
  std::string title, version, description, blocked, error;
  std::vector<std::string> needs;
  int api = 1;
  bool enabled = true, crashed = false, dead = true, waiting = false, started = false, ticks = false, stopped = false;
  lua_State* thread = nullptr;
  int thread_ref = LUA_NOREF, env_ref = LUA_NOREF;
  double wake = 0.0, frame_ms = 0.0, average_ms = 0.0;
  uint32_t pad_seen = 0;
  std::unordered_map<std::string, bool> keys_seen;
};

struct Pad {
  uint32_t buttons = 0;
  float axes[6] = {};
  bool connected = false;
};

struct Host {
  lua_State* lua = nullptr;
  PPCContext* ctx = nullptr;
  uint8_t* base = nullptr;
  Mod* current = nullptr;
  double resumed_at = 0.0;
  uint32_t frame = 0, hero = 0;
  bool changed_game = false;
  std::string script;
  Pad pad;
  std::vector<Mod> mods;
};

constexpr int kApiVersion = 3;
constexpr const char* kLoadedLibraries = "gtav.loaded";
constexpr const char* kSharedStore = "_shared";
constexpr size_t kLongestLine = 200, kLongestError = 600;

extern Host g_host;

double NowMs();
const char* LanguageCode();
std::filesystem::path Folder();
std::string FirstLine(const char* text, size_t longest = kLongestLine);
Status StatusOf(const Mod& mod);

void RegisterApi(lua_State* lua);
void PushEnvironment(lua_State* lua);
void MakeProxies(lua_State* lua);
void ReadPad();
void SeeInput(Mod& mod);
void HideFromGame(uint32_t buttons);
std::string StoredText(const std::string& store, const std::string& key);
void StoreText(const std::string& store, const std::string& key, const std::string& value);
void SaveStores();

void BeginCommand(const char* command);
void EndCommand();

}  // namespace gtav::mods
