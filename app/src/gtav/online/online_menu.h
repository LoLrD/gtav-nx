#pragma once

#include "../../game_menu.h"

#include <rex/ppc.h>

#include <cstdint>
#include <string>

namespace gtav::online {

struct Facts {
  bool on = false;
  bool can_enter = false;
  bool session = false;
  bool freemode = false;
  bool story = false;
  bool intro_done = false;
  int32_t transition = 0;
  uint32_t players = 0;
};

blur::GameMenuRowsHook MenuRows(blur::GameMenuRowsHook rows);
blur::GameMenuCommandHook MenuCommand(blur::GameMenuCommandHook command);
void InstallMenu();
void TickMenu(PPCContext& ctx, uint8_t* base, const Facts& facts);

void AskForCode();
void ShowInvitation();
void FollowGame();
bool Entering();
std::string Invite();
bool JoinByCode(const std::string& code);

}  // namespace gtav::online
