#include <rex/platform.h>
#include <rex/system_user.h>

#include <algorithm>
#include <cstring>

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

std::string SystemUserName() {
#if REX_PLATFORM_SWITCH
  if (R_FAILED(accountInitialize(AccountServiceType_Application)))
    return {};
  AccountUid uid{};
  if (R_FAILED(accountGetPreselectedUser(&uid)) || !accountUidIsValid(&uid))
    accountGetLastOpenedUser(&uid);
  std::string name;
  AccountProfile profile;
  if (accountUidIsValid(&uid) && R_SUCCEEDED(accountGetProfile(&profile, uid))) {
    AccountProfileBase base{};
    if (R_SUCCEEDED(accountProfileGet(&profile, nullptr, &base)))
      name.assign(base.nickname, strnlen(base.nickname, sizeof(base.nickname)));
    accountProfileClose(&profile);
  }
  accountExit();
  return name;
#else
  return {};
#endif
}

}  // namespace rex
