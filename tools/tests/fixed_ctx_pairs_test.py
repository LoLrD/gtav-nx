#!/usr/bin/env python3
"""RENUT_FIXED_CTX_CHECK (rex/ppc/fixed_ctx.h, sdk/src/core/fixed_ctx_switch.cpp) run for real: host code enters game functions through a
plain pointer; the game goes on with the right registers, the caller keeps its own x27, each pair is named once, and
tools/fixed_ctx_pairs.py finds both functions of a pair in the link map. Needs an aarch64 Linux g++ (the build image has one):

  docker run --rm -v "$PWD:/w:ro" -w /w -e PYTHONDONTWRITEBYTECODE=1 gtav-ultimate-build python3 tools/tests/fixed_ctx_pairs_test.py"""
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CONTEXT = '''#include <cstdint>
struct PPCContext { uint64_t r3, r4, r5; };
#include <rex/ppc/func.h>
'''
GAME = '''#define REX_GUEST_TU 1
''' + CONTEXT + '''#define REX_FUNC_PROLOGUE() ((void)0)
#define DEFINE_REX_FUNC(name) extern "C" REX_FUNC(name) __attribute__((alias("__imp__" #name), weak, noinline)); \\
  REX_EXTERN(__imp__##name); REX_EXTERN(__imp__##name)
#include <rex/ppc/fixed_ctx_on.h>
REX_EXTERN(host_hook);
static inline void inl_sub_82000100(PPCContext& __restrict REX_CTX_NAME, uint8_t* base) {
	REX_FUNC_PROLOGUE();
	ctx.r3 += 1;
}
DEFINE_REX_FUNC(sub_82000300) {
	REX_FUNC_PROLOGUE();
	ctx.r3 = ctx.r3 * 3 + 1;
	return;
}
DEFINE_REX_FUNC(sub_82000200) {
	REX_FUNC_PROLOGUE();
	inl_sub_82000100(ctx, base);
	ctx.r4 += 5;
	__imp__sub_82000300(ctx, base);
	ctx.r3 += ctx.r4 * base[ctx.r5 & 7];
	return;
}
DEFINE_REX_FUNC(sub_82000400) {
	REX_FUNC_PROLOGUE();
	ctx.r3 += 2;
	host_hook(ctx, base);
	ctx.r3 += ctx.r4;
	REX_MUSTTAIL return __imp__sub_82000300(ctx, base);
}
#include <rex/ppc/fixed_ctx_off.h>
extern "C" REX_FUNC(sub_82000500) {
  REX_CTX_CHECK(ctx, &sub_82000500);
  (*rex_ctx_reg).r3 += 7;
}
'''
HOST = CONTEXT + '''#include <cstdio>
#include <cstdlib>
REX_EXTERN(__imp__sub_82000200);
REX_EXTERN(__imp__sub_82000300);
REX_EXTERN(__imp__sub_82000400);
REX_EXTERN(sub_82000500);
extern "C" size_t RexCtxNextPair(size_t slot, const char** name, uint32_t* caller);
extern "C" uint64_t WithX27(PPCFunc* function, PPCContext* ctx, uint8_t* base, uint64_t x27);
__asm__(".text\\n.type WithX27, %function\\nWithX27:\\n stp x29, x30, [sp, #-32]!\\n str x27, [sp, #16]\\n mov x27, x3\\n mov x9, x0\\n"
        " mov x0, x1\\n mov x1, x2\\n blr x9\\n mov x0, x27\\n ldr x27, [sp, #16]\\n ldp x29, x30, [sp], #32\\n ret\\n.size WithX27, . - WithX27\\n");
uint8_t memory[8] = {1, 2, 3, 4, 5, 6, 7, 8};
PPCFunc* volatile inner = &__imp__sub_82000300;
extern "C" void host_hook(PPCContext& ctx, uint8_t* base) {
  PPCContext own{ctx.r3, 0, 0};
  inner(own, base);
  ctx.r4 = own.r3;
}
[[gnu::noinline]] void first_caller(PPCFunc* f, PPCContext& ctx) { f(ctx, memory); __asm__ volatile(""); }
[[gnu::noinline]] void second_caller(PPCFunc* f, PPCContext& ctx) { f(ctx, memory); __asm__ volatile("nop"); }
bool same(const PPCContext& a, const PPCContext& b) { return a.r3 == b.r3 && a.r4 == b.r4 && a.r5 == b.r5; }
int main() {
  PPCFunc* const all[] = {&__imp__sub_82000200, &__imp__sub_82000300, &__imp__sub_82000400, &sub_82000500};
  int bad = 0;
  for (uint64_t i = 0; i < 1000; ++i)
    for (PPCFunc* f : all) {
      PPCContext gate{i, i * 7, i}, a = gate, b = gate, c = gate;
      rex::ppc::CallGuest(f, gate, memory);
      first_caller(f, a);
      second_caller(f, b);
      const uint64_t x27 = 0x1234567890ABCDEFull ^ i;
      bad += WithX27(f, &c, memory, x27) != x27;
      bad += !same(gate, a) + !same(gate, b) + !same(gate, c);
    }
  PPCContext one{2, 3, 4};
  rex::ppc::CallGuest(all[0], one, memory);
  bad += one.r3 != (2 + 1) * 3 + 1 + 8 * 5 || one.r4 != 8;
  size_t pairs = 0;
  const char* name;
  uint32_t caller;
  for (size_t slot = 0; (slot = RexCtxNextPair(slot, &name, &caller)) != 0; ++pairs) std::printf("table %s %x\\n", name, caller);
  std::printf("bad %d, pairs %zu\\n", bad, pairs);
  return bad != 0;
}
'''
LOGGING = '''#pragma once
#include <cstdio>
#define FMT_HEADER_ONLY
#include <fmt/format.h>
#define REXLOG_WARN(...) std::puts(fmt::format(__VA_ARGS__).c_str())
namespace rex { inline void FlushLogging() {} }
'''
bad = 0


def check(what, ok):
    global bad
    print(('ok      ' if ok else 'FAILED  ') + what)
    bad += not ok


if platform.machine() != 'aarch64' or not shutil.which('g++'):
    print('fixed_ctx_pairs_test: no aarch64 Linux g++ here: not run')
    sys.exit(0)
with tempfile.TemporaryDirectory() as d:
    at = lambda *n: os.path.join(d, *n)
    os.makedirs(at('rex'))
    for name, text in (('game.cpp', GAME), ('host.cpp', HOST), ('rex/logging.h', LOGGING), ('rex/platform.h', '#pragma once\n#define REX_PLATFORM_SWITCH 1\n')):
        open(at(name), 'w').write(text)
    flags = ['g++', '-std=gnu++23', '-O2', '-fPIE', '-ffunction-sections', '-D__SWITCH__', '-DRENUT_FIXED_CTX', '-DRENUT_FIXED_CTX_CHECK', '-D_start=__executable_start',
             '-I' + d, '-I' + os.path.join(ROOT, 'sdk', 'include'), '-I' + os.path.join(ROOT, 'sdk', 'thirdparty', 'fmt', 'include')]
    sources = [at('game.cpp'), at('host.cpp'), os.path.join(ROOT, 'sdk', 'src', 'core', 'fixed_ctx_switch.cpp')]
    built = subprocess.run([*flags, *sources, '-pie', '-Wl,-Map=' + at('t.map'), '-o', at('t')], capture_output=True, text=True)
    check('builds', built.returncode == 0)
    if built.returncode:
        sys.exit(built.stderr[:4000])
    ran = subprocess.run([at('t')], capture_output=True, text=True, timeout=60)
    print(ran.stdout)
    lines = [l for l in ran.stdout.split('\n') if l.startswith('[fixed ctx]')]
    check('the same registers as through the gate, x27 left as it was', ran.returncode == 0 and 'bad 0,' in ran.stdout)
    check('each pair once: four functions from three callers, and the hook\'s own call', len(lines) == len(set(lines)) == 13 and 'pairs 13' in ran.stdout)
    open(at('log'), 'w').write(ran.stdout)
    said = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'fixed_ctx_pairs.py'), at('log'), '--map', at('t.map')], capture_output=True, text=True)
    print(said.stdout + said.stderr)
    for f in ('__imp__sub_82000200', '__imp__sub_82000300', '__imp__sub_82000400', 'sub_82000500'):
        for caller in ('first_caller', 'second_caller'):
            check('%s by %s' % (f, caller), re.search(r'^%s +called by %s\(' % (f, caller), said.stdout, re.M) is not None)
    check('__imp__sub_82000300 by host_hook', re.search(r'^__imp__sub_82000300 +called by host_hook ', said.stdout, re.M) is not None)
print('FAILED: %d' % bad if bad else 'ALL OK')
sys.exit(bad != 0)
