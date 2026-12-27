#include "online_rows.h"

#include "../gtav_script_call.h"
#include "script_code.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <array>
#include <initializer_list>
#include <iterator>
#include <string_view>
#include <utility>
#include <vector>

REXCVAR_DECLARE(bool, gtav_game_menu);

namespace gtav::menu {

namespace {

struct ScriptPatch {
  std::string_view script;
  uint32_t code_length;
  std::vector<ScriptEdit> edits;
  const char* outcome;
};

constexpr uint8_t kNothing = 0x00, kMinus = 0x02, kNot = 0x06, kGreater = 0x0A, kByte = 0x25, kDrop = 0x2B,
                  kNative = 0x2C, kLeave = 0x2E, kLocal = 0x38, kStatic = 0x50, kSetFarStatic = 0x51, kJump = 0x55,
                  kJumpIfNot = 0x56, kCall = 0x5D, kSwitch = 0x62, kMinusOne = 0x6D, kZero = 0x6E;
constexpr uint8_t kJobs = 0, kPlaylists = 3, kPlayers = 4, kOtherCharacter = 11, kOptions = 12, kLeaveOnline = 14,
                  kChooseCharacter = 15, kPlay = 16;

constexpr uint8_t Number(uint32_t value) { return uint8_t(kZero + value); }

void Append(std::vector<uint8_t>& code, std::initializer_list<uint8_t> bytes) {
  code.insert(code.end(), bytes);
}

void ShowOnly(std::vector<uint8_t>& code, std::initializer_list<uint8_t> rows) {
  Append(code, {kLocal, 0, kSwitch, uint8_t(rows.size())});
  constexpr size_t kCaseSize = 6, kHiddenSize = 4;
  size_t after = rows.size();
  for (uint8_t row : rows) Append(code, {0, 0, 0, row, 0, uint8_t(--after * kCaseSize + kHiddenSize)});
  Append(code, {kZero, kLeave, 1, 1, Number(1), kLeave, 1, 1});
}

std::vector<uint8_t> RowFilter() {
  std::vector<uint8_t> online, story;
  ShowOnly(online, {kJobs, kJoinByCodeRow, kInviteFriendRow, kPlaylists, kPlayers, kOtherCharacter, kOptions, kLeaveOnline});
  ShowOnly(story, {kJoinByCodeRow, kChooseCharacter, kPlay});
  std::vector<uint8_t> code = {kJumpIfNot, 0, uint8_t(online.size())};
  code.insert(code.end(), online.begin(), online.end());
  code.insert(code.end(), story.begin(), story.end());
  return code;
}

ScriptEdit Skip(uint32_t from, std::vector<uint8_t> was, uint32_t to) {
  const uint32_t distance = to - (from + 3);
  return {from, std::move(was), {kJump, uint8_t(distance >> 8), uint8_t(distance)}};
}

ScriptEdit TellPort(uint32_t from, uint32_t row) {
  return {from, {kByte, 8, kCall, 0x03, 0x20, 0xF7}, {Number(row), kNative, 4, 0, 0xCF, kNothing}};
}

ScriptEdit Fixed(uint32_t from, uint32_t value) { return {from, {kLocal, 2}, {Number(value), kNothing}}; }

ScriptEdit Renumber(uint32_t from, uint32_t was, uint8_t place, uint32_t now) {
  return {from, {Number(was), 0x3C, place}, {Number(now)}};
}

struct OptionRow {
  uint8_t id;
  uint32_t drawn, updated;
};

void DropMatchmakingOptions(std::vector<ScriptEdit>& edits) {
  constexpr OptionRow kRowsBelow[] = {{9, 176670, 202241},  {10, 176392, 201942}, {11, 176710, 202284},
                                      {12, 176208, 201746}, {13, 176750, 202327}, {14, 176908, 202497},
                                      {15, 176790, 202370}, {17, 176342, 201888}};
  constexpr uint8_t kMatchmaking = 8, kRemainHost = 16, kNoRow = 0xFF, kPlace = 9;
  for (const OptionRow& row : kRowsBelow) {
    const uint8_t place = uint8_t(row.id - 1 - (row.id > kRemainHost));
    edits.push_back({row.drawn, {kLocal, 3}, {kByte, place}});
    edits.push_back({row.updated, {kStatic, 0x03, 0xCA}, {kByte, place, kNothing}});
  }
  edits.insert(edits.end(),
               {{176624, {kByte, kMatchmaking, 0x57}, {kByte, kNoRow}},
                {176942, {kByte, kRemainHost, 0x57}, {kByte, kNoRow}},
                {202739, {0x2D, 1, 0, 9, 0}, {0x2D, 1, 0, kPlace + 1, 0}},
                {202744, {0x43, 0x35, 0x9F, 0x63, 0x37, 3, 0x65, 0x10, kLocal, 0, 0x37, 3, 0x68, 0x10},
                 {kLocal, 0, kLocal, 0, kByte, kMatchmaking, kGreater, kMinus, 0x39, kPlace, 0, 0, 0, 0}},
                {203052, {kLocal, 0, kStatic}, {kLocal, kPlace}},
                {203097, {kLocal, 0, kStatic}, {kLocal, kPlace}},
                {203130, {kLocal, 0, kZero}, {kLocal, kPlace}}});
}

void PutPlayFirst(std::vector<ScriptEdit>& edits) {
  constexpr uint8_t kSetLocal = 0x39, kSetStatic = 0x3C, kPlaceOfPlay = 0xDF, kPlace = 5, kRow = 2;
  constexpr uint8_t kOr = 0x20, kJumpIfSame = 0x58;
  edits.insert(edits.end(),
               {{205429,
                 {kZero, kSetLocal, kPlace, kByte, 0xA6, 0x63, kSetLocal, 6, Number(1), kSetLocal, 7, kZero, kSetLocal, kRow},
                 {kNative, 1, 0, 0x0A, kNot, kSetLocal, kPlace, kZero, kSetLocal, kRow, 0, 0, 0, 0}},
                {205954,
                 {kCall, 0x03, 0x53, 0x59, Number(6), 0x57, 0, 3, kZero, kSetLocal, 7},
                 {kZero, kSetLocal, kPlace, kZero, kSetStatic, kPlaceOfPlay, 0, 0, 0, 0, 0}},
                {69954,
                 {kStatic, 0x03, 0xFF, kMinusOne, kJumpIfSame, 0, 0x20, kNative, 1, 0, 0x0A, kNot, kJumpIfNot, 0, 0x0B},
                 {kStatic, 0x03, 0xFF, kMinusOne, kJumpIfSame, 0, 13,
                  kByte, 131, kSetLocal, 4,
                  kStatic, 0x03, 0xFF, kSetLocal, 5,
                  kMinusOne, kSetFarStatic, 0x03, 0xFF,
                  kLocal, 5, kStatic, 0x03, 0xA6, kOr, kNative, 1, 0, 0x0A, kOr, kNot, kJumpIfNot, 0, 4,
                  kByte, kPlay, kSetLocal, 5}},
                {204597,
                 {Number(1), kZero, 0x4F, 0x03, 0xA7, 0x36, 1},
                 {kByte, kPlay, kSetFarStatic, 0x03, 0xA8, 0, 0}}});
}

std::vector<ScriptEdit> OnlineTabRows() {
  std::vector<ScriptEdit> edits = {
      {217668, {kJumpIfNot, 0x00, 0x41, kLocal, 0, kSwitch, 6}, RowFilter()},
      {16892, {0x00, 0x2D}, {0x00, 0x2A}},
      {16898, {0x00, 0x67}, {0x00, 0x24}},
      {205555, {kZero, 0x39, 7}, {Number(1)}},
      {205662, {kZero, 0x39, 7}, {Number(1)}},
      TellPort(193996, kJoinByCodeRow),
      TellPort(194018, kInviteFriendRow),
      Skip(208841, {kZero, Number(2), 0x50}, 208887),
      {208930,
       {kZero, kLocal, 2, kStatic, 0x03, 0xB7, kLocal, 2, kLocal, 3, 0x43, 0x36, 0x5C, 0x63},
       {kStatic, 0x03, 0xA9, kNot, kJumpIfNot, 0, 4, Number(3), kSetFarStatic, 0x03, 0xA9, kJump, 0, 0x40}},
      {199831, {Number(5), kStatic, 0x03, 0xB7}, {Number(1)}},
      {199861, {Number(5), kZero, kZero, kCall}, {Number(1)}},
      Fixed(209009, 0),
      Fixed(209014, 3),
      Skip(209028, {kLocal, 2, 0x3D}, 209101),
      Fixed(209102, 1),
      Fixed(209107, 5),
      {58752, {kStatic, 0x03, 0xA6, 0x4F, 0x03, 0xA7, 0x35, 1}, {kStatic, 0x03, 0xA9, Number(3), kGreater, 0, 0, 0}},
      Skip(209161, {kZero, Number(1), 0x50}, 209278),
      Skip(210358, {kZero, 0x3B, 0xB3}, 210381),
      Skip(210407, {kZero, 0x3B, 0xB4}, 210505),
      Skip(210448, {kZero, 0x3B, 0xB4}, 210505),
      Renumber(204620, 0, 0xB3, 3),
      Renumber(204629, 3, 0xB1, 0),
      Skip(210127, {kZero, 0x3B, 0xAD}, 210175),
      {16823, {kLocal, 2, 0x3C, 0xAD, kLocal, 2, 0x3D, 1, 0x39, 2}, {kMinusOne, 0x3C, 0xAD, 0, 0, 0, 0, 0, 0, 0}},
      Skip(211698, {kZero, 0x3B, 0xC6}, 211770),
      Skip(211898, {kZero, 0x3B, 0xCA}, 211918),
      Renumber(231, 2, 0xC6, 6),
      Renumber(234, 3, 0xC7, 7),
      Renumber(237, 4, 0xC8, 2),
      Renumber(240, 5, 0xC9, 3),
      {243, {Number(6), 0x3C, 0xCA}, {kMinusOne}},
      Renumber(246, 7, 0xCB, 4),
      {249, {kByte, 8, 0x3C, 0xCC}, {Number(5), kNothing}},
  };
  PutPlayFirst(edits);
  DropMatchmakingOptions(edits);
  return edits;
}

std::vector<ScriptEdit> SilentHelp() {
  constexpr uint32_t kStoreHelp = 715724, kFindFriendsHelp = 742177, kChallengeHelp = 742891,
                     kChallengeHelpAgain = 743503, kCrewHelp = 750367;
  std::vector<ScriptEdit> edits;
  for (uint32_t help : {kStoreHelp, kFindFriendsHelp, kChallengeHelp, kChallengeHelpAgain, kCrewHelp})
    edits.push_back({help, {kCall, 0x07, 0x9E, 0x63}, {kDrop, kDrop, kNothing, kNothing}});
  return edits;
}

std::vector<ScriptEdit> RaceWhenNoJobIsOpen() {
  constexpr uint32_t kRace = 2;
  const auto back = [](uint32_t from, uint8_t was, uint32_t to) {
    const uint32_t distance = to - (from + 3);
    return ScriptEdit{from, {kJumpIfNot, 0x00, was}, {kJumpIfNot, uint8_t(distance >> 8), uint8_t(distance)}};
  };
  return {{155884, {kZero, kCall, 0x04, 0x92, 0x8D}, {Number(kRace)}},
          {156754, {kZero, kCall, 0x04, 0x92, 0x8D}, {Number(kRace)}},
          back(155983, 0xDA, 155884),
          back(156856, 0xA4, 156754)};
}

std::vector<ScriptEdit> PlaylistReadFromDisk(uint32_t at, std::array<uint8_t, 3> call) {
  constexpr uint32_t kOtherList = 78, kDone = 145, kOtherDone = 208;
  const std::vector<uint8_t> was = {kCall, call[0], call[1], call[2], Number(1), kLeave, 14, 1};
  return {Skip(at, was, at + kDone), Skip(at + kOtherList, was, at + kOtherDone)};
}

ScriptEdit JobCodesFromPlaylist(uint32_t at, std::array<uint8_t, 3> call, std::array<uint8_t, 2> native) {
  constexpr uint8_t kField = 0x41, kFarAddress = 0x46, kAddress = 0x40, kElement = 0x34, kText = 0x65, kTextSize = 24;
  constexpr uint8_t kCodes = 0x04, kCodesLow = 0x60, kJobs = 63, kIndex = 9;
  return {at,
          {kCall, call[0], call[1], call[2], kNot, kJumpIfNot, 0, 62, kLocal, 0, kField, kIndex, kNative, 5, native[0],
           native[1], kLocal, 0, kField, kIndex, kLocal, 1, kFarAddress, kCodes, kCodesLow, kElement},
          {kLocal, 0, kField, kIndex, kLocal, 1, kFarAddress, kCodes, kCodesLow, kElement, 6,
           kLocal, 0, kField, kIndex, kLocal, 1, kAddress, kJobs, kElement, 66, kText, kTextSize, kJump, 0, 44}};
}

ScriptEdit PlaylistListReadFromDisk(uint32_t at) { return Skip(at, {Number(1), kLeave, 13, 1}, at + 908); }

std::vector<ScriptEdit> Join(std::vector<ScriptEdit> edits, std::vector<ScriptEdit> more) {
  edits.insert(edits.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
  return edits;
}

const std::vector<ScriptPatch>& Patches() {
  constexpr const char* kPlaylistsOpen = "a playlist read from the disc counts as read";
  static const std::vector<ScriptPatch> patches = {
      {"pausemenu_multiplayer", 0x54745,
       Join(Join(OnlineTabRows(), PlaylistReadFromDisk(88826, {0x01, 0xAE, 0x45})), {PlaylistListReadFromDisk(221795), JobCodesFromPlaylist(89857, {0x00, 0x15, 0xAF}, {0x01, 0x02})}),
       "the Online tab lists only what works without the publisher's servers"},
      {"freemode", 0x1856E2, SilentHelp(), "GTA Online no longer advises the store, crews and friends lists"},
      {"fmmc_launcher", 0x12F1DB,
       Join(Join(RaceWhenNoJobIsOpen(), PlaylistReadFromDisk(29432, {0x00, 0x90, 0xED})), {PlaylistListReadFromDisk(176275), JobCodesFromPlaylist(30463, {0x01, 0x8D, 0xDC}, {0x00, 0xCE})}),
       "Quick Job falls back to a race when no job of the kind is open"},
      {"fm_maintain_cloud_header_data", 0x205EA, {PlaylistListReadFromDisk(3482)}, kPlaylistsOpen},
      {"fmmc_playlist_controller", 0x5FA8C,
       Join(PlaylistReadFromDisk(289491, {0x04, 0xBF, 0x29}), {JobCodesFromPlaylist(290522, {0x05, 0xBA, 0xC3}, {0x01, 0xA4})}),
       kPlaylistsOpen},
      {"net_cloud_mission_loader", 0x18970,
       Join(PlaylistReadFromDisk(15127, {0x00, 0x57, 0x52}), {JobCodesFromPlaylist(16147, {0x00, 0x25, 0xC4}, {0x00, 0x12})}),
       kPlaylistsOpen},
      {"appmpjoblistnew", 0x20A2C,
       Join(PlaylistReadFromDisk(9744, {0x00, 0x44, 0x98}), {JobCodesFromPlaylist(10775, {0x01, 0x41, 0xFC}, {0x00, 0x34})}),
       kPlaylistsOpen},
#if GTAV_ONLINE
      {"selector", 0x58246, {{360200, {kCall, 0x05, 0x81, 0xE4}, {Number(1), kNothing, kNothing, kNothing}}},
       "the wheel's Online slot waits for no server"},
#endif
  };
  return patches;
}

}  // namespace

void TidyOnlineRows(uint8_t* base, uint32_t program) {
  if (!REXCVAR_GET(gtav_game_menu)) return;
  for (const ScriptPatch& patch : Patches())
    if (EditScript(base, program, gtav::script::Joaat(patch.script), patch.code_length, patch.edits))
      REXLOG_INFO("[menu] {}", patch.outcome);
}

}  // namespace gtav::menu
