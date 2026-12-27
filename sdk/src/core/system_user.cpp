#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/system_user.h>

#include <algorithm>
#include <cstring>
#include <utility>

#if REX_PLATFORM_SWITCH
#include <switch.h>
#endif

namespace rex {

std::string GamerName(std::string_view nickname) {
  if (nickname.empty())
    return "User";
  size_t end = std::min<size_t>(nickname.size(), 15);
  while (end < nickname.size() && (static_cast<unsigned char>(nickname[end]) & 0xC0) == 0x80)
    end--;
  return std::string(nickname.substr(0, end));
}

#if REX_PLATFORM_SWITCH
namespace {

std::string Nickname(AccountUid uid) {
  AccountProfile profile;
  if (R_FAILED(accountGetProfile(&profile, uid)))
    return {};
  AccountProfileBase base{};
  std::string name;
  if (R_SUCCEEDED(accountProfileGet(&profile, nullptr, &base)))
    name.assign(base.nickname, strnlen(base.nickname, sizeof(base.nickname)));
  accountProfileClose(&profile);
  return name;
}

}  // namespace

std::string SystemUserName() {
  if (const Result rc = accountInitialize(AccountServiceType_Application); R_FAILED(rc)) {
    REXLOG_WARN("[user] the console's account service does not answer (0x{:08X})", rc);
    return {};
  }
  AccountUid preselected{}, last{}, users[ACC_USER_LIST_SIZE] = {};
  s32 count = 0;
  accountGetPreselectedUser(&preselected);
  accountGetLastOpenedUser(&last);
  accountListAllUsers(users, ACC_USER_LIST_SIZE, &count);
  const std::pair<const char*, AccountUid> choices[] = {
      {"the user chosen at the start", preselected}, {"the last user", last}, {"the first user", users[0]}};
  std::string name;
  for (const auto& [which, uid] : choices) {
    if (!accountUidIsValid(&uid))
      continue;
    name = Nickname(uid);
    if (name.empty())
      continue;
    REXLOG_INFO("[user] the player's name comes from {}, {} on the console", which, count);
    break;
  }
  if (name.empty())
    REXLOG_WARN("[user] no name in the console's profiles, {} of them", count);
  accountExit();
  return name;
}
#else
std::string SystemUserName() { return {}; }
#endif

}  // namespace rex
