#include <rex/system_language.h>

#include <cctype>
#include <cstring>
#include <string>

#if defined(__SWITCH__)
#include <switch.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace rex {

namespace {

std::string Lower(std::string_view text) {
  std::string lower(text);
  for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
  return lower;
}

}  // namespace

uint32_t XLanguageFromCode(std::string_view code) {
  const std::string lower = Lower(code);
  const std::string primary = lower.substr(0, lower.find_first_of("-_"));
  if (primary == "ja") return 2;
  if (primary == "de") return 3;
  if (primary == "fr") return 4;
  if (primary == "es") return 5;
  if (primary == "it") return 6;
  if (primary == "ko") return 7;
  if (primary == "zh") {
    for (std::string_view traditional : {"hant", "tw", "hk", "mo"})
      if (lower.find(traditional, primary.size()) != std::string::npos) return 8;
    return 10;
  }
  if (primary == "pt") return 9;
  if (primary == "pl") return 11;
  if (primary == "ru") return 12;
  return 1;
}

uint32_t SystemLanguage() {
#if defined(__SWITCH__)
  uint64_t code = 0;
  if (R_FAILED(setInitialize())) return 1;
  const Result rc = setGetSystemLanguage(&code);
  setExit();
  if (R_FAILED(rc)) return 1;
  const char* text = reinterpret_cast<const char*>(&code);
  return XLanguageFromCode(std::string_view(text, strnlen(text, sizeof(code))));
#elif defined(__APPLE__)
  CFArrayRef languages = CFLocaleCopyPreferredLanguages();
  uint32_t language = 1;
  if (languages && CFArrayGetCount(languages) > 0) {
    char buffer[32] = {};
    if (CFStringGetCString(static_cast<CFStringRef>(CFArrayGetValueAtIndex(languages, 0)), buffer, sizeof(buffer),
                           kCFStringEncodingUTF8))
      language = XLanguageFromCode(buffer);
  }
  if (languages) CFRelease(languages);
  return language;
#else
  return 1;
#endif
}

}  // namespace rex
