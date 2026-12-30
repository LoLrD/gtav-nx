import pathlib
import re
import subprocess
import sys
import tempfile

import compilers

ROOT = pathlib.Path(__file__).resolve().parents[2]
SETTINGS = ROOT / 'app/src/gtav/gtav_settings.cpp'
WRITER = ROOT / 'sdk/src/system/achievement_manager.cpp'

MAIN = r"""
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <rex/filesystem/no_throw.h>
#include <rex/filesystem/rename_rule.h>

#define REX_PLATFORM_SWITCH 1
#define REXCVAR_GET(name) true
#define REXLOG_INFO(...) ((void)0)
#define REXSYS_WARN(...) ((void)0)

namespace fs = std::filesystem;

struct PowerCut {};

namespace disk {
bool taken_name_refused = false;
int step = 0, cut_at = 0;

void Step() {
  if (++step == cut_at) throw PowerCut{};
}

size_t Write(const void* p, size_t, size_t n, FILE* file) {
  for (size_t i = 0; i < n; ++i) {
    try {
      Step();
    } catch (const PowerCut&) {
      std::fclose(file);
      throw;
    }
    std::fputc(static_cast<const char*>(p)[i], file);
  }
  return n;
}

int Close(FILE* file) {
  std::fclose(file);
  Step();
  return 0;
}

void Rename(const fs::path& from, const fs::path& to, std::error_code& ec) {
  Step();
  if (taken_name_refused && fs::exists(to))
    ec = std::make_error_code(std::errc::file_exists);
  else
    fs::rename(from, to, ec);
}

void Remove(const fs::path& path, std::error_code& ec) {
  Step();
  fs::remove(path, ec);
}
}  // namespace disk

fs::path g_folder;
std::map<std::string, std::string> g_flags;

namespace rex::filesystem {
fs::path GetExecutableFolder() { return g_folder; }
FILE* OpenFile(const fs::path& path, std::string_view mode) {
  disk::Step();
  return std::fopen(path.string().c_str(), std::string(mode).c_str());
}
}  // namespace rex::filesystem

namespace rex::cvar {
bool SetFlagByName(std::string_view name, std::string_view value) {
  g_flags[std::string(name)] = value;
  return true;
}
std::string GetFlagByName(std::string_view name) { return g_flags.at(std::string(name)); }
}  // namespace rex::cvar

namespace rex::system {
@WRITER@
}

@SETTINGS@

int g_failures = 0;

void Check(bool ok, const char* what, int cut, int cut_start) {
  if (!ok && ++g_failures < 20)
    std::printf("FAILED: %s (refuses a taken name: %d, cut %d, cut at the start %d)\n", what, disk::taken_name_refused, cut, cut_start);
}

std::map<std::string, std::string> Values(const std::string& mark) {
  std::map<std::string, std::string> values;
  for (std::string_view name : kSettings) values[std::string(name)] = mark + std::string(name).substr(0, 9);
  return values;
}

std::string Text(const std::map<std::string, std::string>& values) {
  std::string text;
  for (std::string_view name : kSettings) text += std::string(name) + '=' + values.at(std::string(name)) + '\n';
  return text;
}

std::string Contents(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

void Put(const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }

template <class Fn>
bool RunsToItsEnd(int cut, Fn&& fn) {
  disk::step = 0;
  disk::cut_at = cut;
  try {
    fn();
  } catch (const PowerCut&) {
    disk::cut_at = 0;
    return false;
  }
  disk::cut_at = 0;
  return true;
}

void Start() {
  FinishCutSave();
  Read();
}

int main(int, char** argv) {
  g_folder = argv[1];
  const fs::path file = g_folder / "gtav_settings.ini", temporary = file.string() + ".tmp", aside = file.string() + ".rexold";
  const auto defaults = Values("default "), before = Values("before "), after = Values("after ");
  const auto alone = [&] { return !fs::exists(temporary) && !fs::exists(aside); };
  int cuts = 0, old_kept = 0, new_kept = 0;
  for (const bool refused : {true, false}) {
    disk::taken_name_refused = refused;
    for (const bool had_file : {true, false}) {
      bool save_ended = false;
      for (int cut = 1; !save_ended; ++cut) {
        bool start_ended = false;
        for (int cut_start = 1; !start_ended; ++cut_start, ++cuts) {
          for (const fs::path& path : {file, temporary, aside}) fs::remove(path);
          if (had_file) Put(file, Text(before));
          g_flags = after;
          save_ended = RunsToItsEnd(cut, Save);
          Check(!save_ended || (Contents(file) == Text(after) && alone()), "a whole save leaves the new file alone", cut, cut_start);
          g_flags = defaults;
          start_ended = RunsToItsEnd(cut_start, Start);
          g_flags = defaults;
          Start();
          const bool is_new = g_flags == after, is_old = g_flags == (had_file ? before : defaults);
          Check(is_new || is_old, "every row is of one save", cut, cut_start);
          Check(!save_ended || is_new, "a whole save is read back", cut, cut_start);
          Check(alone(), "nothing is left beside the file", cut, cut_start);
          (is_new ? new_kept : old_kept) += 1;
          g_flags = after;
          Save();
          Check(Contents(file) == Text(after) && alone(), "the next save works", cut, cut_start);
        }
      }
    }
  }
  Put(file, "gtav_resolution=720\r\nunknown=1\ngtav_units=\ngtav_plate=NX 2080\n");
  g_flags = defaults;
  Start();
  auto expected = defaults;
  expected["gtav_resolution"] = "720\r";
  expected["gtav_plate"] = "NX 2080";
  Check(g_flags == expected, "an older file is read as before", 0, 0);
  std::printf("%d cuts, the settings before the save %d times, the new ones %d times: %s\n", cuts, old_kept, new_kept,
              g_failures ? "FAILED" : "all pass");
  return g_failures != 0;
}
"""


def taken(text, start, end):
    found = re.findall(rf'^{re.escape(start)}.*?^{re.escape(end)}\n', text, re.S | re.M)
    if len(found) != 1:
        sys.exit(f'FAILED: {start} stands {len(found)} times')
    return found[0]


def on_the_disk(text, calls):
    for call, count in calls.items():
        if text.count(call) != count:
            sys.exit(f'FAILED: {call} stands {text.count(call)} times, not {count}')
    return re.sub(r'std::(?:filesystem::)?f?(write|close|rename|remove)\(', lambda m: f'disk::{m[1].capitalize()}(', text)


def main():
    settings, writer = SETTINGS.read_text(encoding='utf-8'), WRITER.read_text(encoding='utf-8')
    ours = ''.join(taken(settings, start, '}') for start in ('void Remove(', 'void FinishCutSave(', 'void Read(', 'void Save('))
    ours = on_the_disk(ours, {'std::filesystem::remove(': 1})
    path = re.search(r'^std::filesystem::path Path\(\).*\n', settings, re.M)[0]
    base = on_the_disk(taken(writer, 'bool WriteTextFileByTmp(', '}'),
                       {'std::fwrite(': 1, 'std::fclose(': 1, 'std::filesystem::rename(': 1, 'std::filesystem::remove(': 2})
    if not re.search(r'FinishCutSave\(\);\s*Read\(\);', settings):
        sys.exit('FAILED: the file is read before a cut save is finished')
    text = MAIN.replace('@WRITER@', base).replace('@SETTINGS@', taken(settings, 'constexpr std::string_view kSettings[]', '};') + path + ours)
    with tempfile.TemporaryDirectory() as folder:
        folder = pathlib.Path(folder)
        (folder / 'test.cpp').write_text(text, encoding='utf-8')
        (folder / 'run').mkdir()
        subprocess.run([compilers.HOST, '-std=c++20', '-O1', *compilers.STATIC, '-I', str(ROOT / 'sdk/include'),
                        str(folder / 'test.cpp'), '-o', str(folder / 'test')], check=True)
        return subprocess.run([str(folder / 'test'), str(folder / 'run')], env=compilers.RUN_ENV).returncode


if __name__ == '__main__':
    sys.exit(main())
