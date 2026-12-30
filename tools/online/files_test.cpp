#include "online_copies.h"
#include "online_files.h"

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <vector>

namespace {

constexpr size_t kBytes = 24206;
constexpr int kBreaks = 3000, kSleeps = 300;

std::vector<char> Version(uint32_t number) {
  std::vector<char> data(kBytes);
  for (size_t at = 0; at + 4 <= data.size(); at += 4) std::memcpy(data.data() + at, &number, 4);
  return data;
}

uint32_t Number(const std::vector<char>& data) {
  uint32_t number = 0;
  std::memcpy(&number, data.data(), 4);
  return number;
}

pid_t WriteForever(const std::filesystem::path& path, uint32_t from) {
  const pid_t child = fork();
  if (child) return child;
  for (uint32_t number = from;; ++number)
    if (!gtav::online::WriteWhole(path, Version(number))) _exit(1);
}

}  // namespace

int main(int, char** argv) {
  const std::filesystem::path path = std::filesystem::path(argv[1]) / "save_char0001.save";
  std::minstd_rand random(1);
  std::uniform_int_distribution<int> wait(0, 4000);
  gtav::online::WriteWhole(path, Version(1));
  uint32_t last = 1;
  int broken = 0, back = 0, aside = 0, unfinished = 0;
  for (int i = 0; i < kBreaks + kSleeps; ++i) {
    const pid_t child = WriteForever(path, last + 1);
    usleep(1000 + wait(random));
    if (i >= kBreaks) {
      kill(child, SIGSTOP);
      usleep(wait(random));
      kill(child, SIGCONT);
      usleep(wait(random));
    }
    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
    aside += !std::filesystem::exists(path);
    unfinished += std::filesystem::exists(path.string() + ".new");
    const std::vector<char> data = gtav::online::ReadWhole(path);
    if (data.size() != kBytes || data != Version(Number(data))) {
      ++broken;
      continue;
    }
    back += Number(data) < last;
    last = Number(data);
  }
  std::printf("%d breaks, %d sleeps, %u versions written: broken %d, older than before %d; caught between two files %d, "
              "with an unfinished file beside %d\n",
              kBreaks, kSleeps, last, broken, back, aside, unfinished);
  return broken || back || !aside || !unfinished;
}
