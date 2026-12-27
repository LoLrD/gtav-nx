#pragma once

namespace gtav {

constexpr int kRussianRow = 6, kSimplifiedChineseRow = 10, kTraditionalChineseRow = 11;

void TextHasNoTranslation();

struct Words {
  const char *en, *ru, *zh;

  consteval Words(const char* english, const char* russian, const char* chinese)
      : en(Written(english)), ru(Written(russian)), zh(Written(chinese)) {}
  explicit consteval Words(const char* same) : Words(same, same, same) {}

 private:
  static consteval const char* Written(const char* text) {
    if (!text || !*text) TextHasNoTranslation();
    return text;
  }
};

constexpr const char* In(int language_row, const Words& words) {
  switch (language_row) {
    case kRussianRow: return words.ru;
    case kSimplifiedChineseRow:
    case kTraditionalChineseRow: return words.zh;
  }
  return words.en;
}

}  // namespace gtav
