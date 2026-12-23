#!/usr/bin/env python3
import os
import signal
import subprocess
import sys
import tempfile

from compilers import HOST, ROOT

SDK = os.path.join(ROOT, 'sdk')
SOURCE = sys.argv[1] if len(sys.argv) > 1 else os.path.join(SDK, 'src', 'core', 'memory_posix.cpp')
CODE = r'''
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <rex/logging.h>
#include <rex/memory/utils.h>

namespace rex {
LogCategoryId RegisterLogCategory(const char*) { return LogCategoryId{0}; }
spdlog::logger* GetLoggerRaw(LogCategoryId) { return nullptr; }
}

using namespace rex::memory;

int main(int argc, char** argv) {
  const std::string mode = argv[1], name = argv[2];
  if (mode == "probe") {
    const int fd = shm_open(("/" + name).c_str(), O_RDWR, 0);
    if (fd < 0) return errno == ENOENT ? 0 : 2;
    shm_unlink(("/" + name).c_str());
    return 1;
  }
  constexpr size_t kLength = 8u << 20;
  const FileMappingHandle handle = CreateFileMappingHandle(name, kLength, PageAccess::kReadWrite, false);
  if (handle == kFileMappingHandleInvalid) return 3;
  auto* first = static_cast<uint8_t*>(MapFileView(handle, nullptr, kLength, PageAccess::kReadWrite, 0));
  auto* second = static_cast<uint8_t*>(MapFileView(handle, nullptr, kLength / 2, PageAccess::kReadWrite, kLength / 2));
  if (!first || !second) return 4;
  std::memset(first, 0x5A, kLength);
  second[123] = 0xA5;
  if (first[kLength / 2 + 123] != 0xA5 || second[124] != 0x5A) return 5;
  if (mode == "close") {
    UnmapFileView(handle, first, kLength);
    UnmapFileView(handle, second, kLength / 2);
    CloseFileMappingHandle(handle, name);
    return 0;
  }
  std::puts("mapped");
  std::fflush(stdout);
  if (mode == "kill") pause();
  std::_Exit(0);
}
'''

if sys.platform != 'darwin':
    print('guest_memory_name_test: left out: the named segments outlive their process on macOS')
    sys.exit(0)

bad = 0
with tempfile.TemporaryDirectory() as work:
    main, tool = os.path.join(work, 'main.cpp'), os.path.join(work, 'tool')
    with open(main, 'w') as f:
        f.write(CODE)
    include = [os.path.join(SDK, 'include'), SDK] + [os.path.join(SDK, 'thirdparty', *path) for path in (
        ('fmt', 'include'), ('spdlog', 'include'), ('simde',), ('utfcpp', 'source'), ('xxHash',), ('cli11', 'include'),
        ('disruptorplus', 'include'), ('tomlplusplus', 'include'))]
    subprocess.run([HOST, '-std=c++23', '-O1', '-w', '-DREX_PLATFORM_MAC=1', '-DSPDLOG_FMT_EXTERNAL', '-DFMT_HEADER_ONLY',
                    *('-I' + path for path in include), main, SOURCE, '-o', tool], check=True)
    for mode in ('exit', 'kill', 'close'):
        name = f'gtav_name_test_{os.getpid()}_{mode[0]}'
        child = subprocess.Popen([tool, mode, name], stdout=subprocess.PIPE, text=True)
        if mode == 'kill' and child.stdout.readline() == 'mapped\n':
            child.send_signal(signal.SIGKILL)
        child.communicate()
        worked = child.returncode == (-signal.SIGKILL if mode == 'kill' else 0)
        gone = subprocess.run([tool, 'probe', name]).returncode == 0
        print(f'  {"ok  " if worked and gone else "FAIL"}  {mode}: both views see the memory {worked}, the name is gone {gone}')
        bad += not (worked and gone)
print('guest_memory_name_test:', 'FAILED' if bad else 'passed')
sys.exit(bool(bad))
