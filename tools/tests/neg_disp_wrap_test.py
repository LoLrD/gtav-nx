#!/usr/bin/env python3
"""Port 891 (ncaa14-nx): REX_ADDR_D wraps a negative displacement at 32 bits.

Takes the macro's text out of sdk/resources/templates/codegen/pch_h.inja, compiles it in a small C++ program (clang++ from
devkitPro's msys2, or CLANGXX) and checks, with a fake window base: a register + displacement that crosses 0 or 2^32
lands where the 360's 32-bit effective address does; a positive displacement keeps the split form (no wrap: a
register near 2^32 plus a positive displacement stays above the window as before); REX_NEG_DISP_SPLIT gives the old
form for every sign.
Run: python tools/tests/neg_disp_wrap_test.py
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TEMPLATE = os.path.join(ROOT, 'sdk/resources/templates/codegen/pch_h.inja')

PROGRAM = r'''
#include <cstdint>
#include <cstdio>
typedef uint32_t u32;
%s
static int failures = 0;
static void Check(bool ok, const char* what) { if (!ok) { std::printf("FAIL: %%s\n", what); ++failures; } }
int main() {
  static uint8_t window[16];
  const uint8_t* base = window + 8;  // so a "below the window" result is a distinct, comparable pointer
  auto off = [&](const uint8_t* p) { return (long long)(p - base); };
#define EA(r, d) off((const uint8_t*)REX_ADDR_D((u32)(r), d))
  Check(EA(0x1000, 4) == 0x1004, "positive displacement");
  Check(EA(0x1000, -4) == 0x0FFC, "negative displacement, no wrap");
#if !defined(REX_NEG_DISP_SPLIT)
  Check(EA(0x2, -4) == 0xFFFFFFFELL, "negative displacement across 0 wraps to 0xFFFFFFFE");  // 2 - 4
  Check(EA(0, -4) == 0xFFFFFFFCLL, "r9 = 0, -4(r9) is 0xFFFFFFFC (NCAA's sub_8247E128)");
#endif
  Check(EA(0xFFFFFFFCu, 8) == 0x100000004LL, "positive displacement is not wrapped (the split form)");
#if defined(REX_NEG_DISP_SPLIT)
  Check(EA(0, -4) == -4, "REX_NEG_DISP_SPLIT: the old split form below the window");
#endif
  std::printf("neg_disp_wrap_test: %%s\n", failures ? "FAILED" : "ok");
  return failures ? 1 : 0;
}
'''


def macro_text():
    text = open(TEMPLATE, 'rb').read().decode('utf-8').replace('\r\n', '\n')
    start = text.index('#if defined(REX_NEG_DISP_SPLIT)')
    end = text.index('#endif', start) + len('#endif')
    return text[start:end]


def main():
    clang = os.environ.get('CLANGXX') or shutil.which('clang++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
    if not os.path.exists(clang) and not shutil.which(clang):
        print('neg_disp_wrap_test: no clang++ (set CLANGXX): skipped')
        return 0
    macro = macro_text()
    check_form = re.search(r'\(int64_t\)\(d\) < 0', macro) is not None
    if not check_form:
        print('FAIL: the macro lost its negative-displacement branch')
        return 1
    rc = 0
    with tempfile.TemporaryDirectory() as tmp:
        for extra in ([], ['-DREX_NEG_DISP_SPLIT']):
            src = os.path.join(tmp, 't.cpp')
            exe = os.path.join(tmp, 't.exe')
            open(src, 'w').write(PROGRAM % macro)
            subprocess.run([clang, '-std=c++20', '-O1', '-Wno-ignored-attributes', *extra, src, '-o', exe], check=True)
            out = subprocess.run([exe], capture_output=True, text=True)
            sys.stdout.write(out.stdout)
            rc |= out.returncode
    return rc


if __name__ == '__main__':
    sys.exit(main())
