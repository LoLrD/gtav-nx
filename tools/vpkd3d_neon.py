#!/usr/bin/env python3
import argparse
import glob
import os
import re
import sys

import file_pool

LANE = (r'{ind}temp\.u32 = \({src}\.u32\[{s}\]&0x7FFFFFFF\);\n'
        r'(?P=ind)vTemp\.u8\[0\] = \(temp\.f32 != temp\.f32\) \|\| \(temp\.f32 > 65504\.0f\) \? 0xFF : '
        r'\(\((?P=src)\.u32\[{s}\]&0x7f800000\)>>23\);\n'
        r'(?P=ind)temp\.u16 = vTemp\.u8\[0\] != 0xFF \? \(\((?P=src)\.u32\[{s}\]&0x7FE000\)>>13\) : 0x0;\n'
        r'(?P=ind){dst}\.u16\[{d}\] = vTemp\.u8\[0\] != 0xFF \? \(vTemp\.u8\[0\] > 0x70 \? '
        r'\(\(\(vTemp\.u8\[0\]-0x70\)<<10\)\+temp\.u16\) : \(0x71-vTemp\.u8\[0\] > 31 \? 0x0 : '
        r'\(\(0x400\+temp\.u16\)>>\(0x71-vTemp\.u8\[0\]\)\)\)\) : 0x7FFF;\n'
        r'(?P=ind)(?P=dst)\.u16\[(?P=d{n})\] \|= \(\((?P=src)\.u32\[{s}\]&0x80000000\)>>16\);\n')
FIRST = LANE.format(ind=r'^(?P<ind>\t+)', src=r'(?P<src>[\w.]+)', s='3', dst=r'(?P<dst>[\w.]+)', d=r'(?P<d3>\d)', n=3)
REST = ''.join(LANE.format(ind='(?P=ind)', src='(?P=src)', s=str(s), dst='(?P=dst)', d=r'(?P<d%d>\d)' % s, n=s)
               for s in (2, 1, 0))
LANES = re.compile(FIRST + REST, re.M)
MACRO_USE = re.compile(r'^(\t+)REX_VPKD3D_F16_4\(([\w.]+), ([\w.]+), (\d), temp, vTemp\);\n', re.M)
LANE_TEXT = ('{0}temp.u32 = ({1}.u32[{2}]&0x7FFFFFFF);\n'
             '{0}vTemp.u8[0] = (temp.f32 != temp.f32) || (temp.f32 > 65504.0f) ? 0xFF : (({1}.u32[{2}]&0x7f800000)>>23);\n'
             '{0}temp.u16 = vTemp.u8[0] != 0xFF ? (({1}.u32[{2}]&0x7FE000)>>13) : 0x0;\n'
             '{0}{3}.u16[{4}] = vTemp.u8[0] != 0xFF ? (vTemp.u8[0] > 0x70 ? (((vTemp.u8[0]-0x70)<<10)+temp.u16) : '
             '(0x71-vTemp.u8[0] > 31 ? 0x0 : ((0x400+temp.u16)>>(0x71-vTemp.u8[0])))) : 0x7FFF;\n'
             '{0}{3}.u16[{4}] |= (({1}.u32[{2}]&0x80000000)>>16);\n')
MARKER = '// vpkd3d128 type 5 as one NEON computation (tools/vpkd3d_neon.py)'
END = '// (end of tools/vpkd3d_neon.py)\n'
MACROS = MARKER + '''
#ifndef REX_VPKD3D_F16_4
#if (defined(__aarch64__) || defined(_M_ARM64)) && !defined(REX_VPKD3D_LANES)
#include <arm_neon.h>
#define REX_VPKD3D_F16_4(dst, src, first, tmp, vtmp)                                                            \\
  do {                                                                                                          \\
    const uint32x4_t rex_pk_x_ = vld1q_u32((src).u32);                                                          \\
    const uint32x4_t rex_pk_a_ = vandq_u32(rex_pk_x_, vdupq_n_u32(0x7FFFFFFFu));                                \\
    const uint32x4_t rex_pk_big_ = vcgtq_u32(rex_pk_a_, vdupq_n_u32(0x477FE000u));                              \\
    const uint32x4_t rex_pk_e_ = vshrq_n_u32(rex_pk_a_, 23);                                                    \\
    const uint32x4_t rex_pk_em_ = vshrq_n_u32(rex_pk_a_, 13);                                                   \\
    const uint32x4_t rex_pk_m_ = vandq_u32(rex_pk_em_, vdupq_n_u32(0x3FFu));                                    \\
    const uint32x4_t rex_pk_den_ = vshlq_u32(vorrq_u32(rex_pk_m_, vdupq_n_u32(0x400u)),                         \\
                                             vsubq_s32(vreinterpretq_s32_u32(rex_pk_e_), vdupq_n_s32(0x71)));   \\
    uint32x4_t rex_pk_h_ = vbslq_u32(vcgtq_u32(rex_pk_e_, vdupq_n_u32(0x70u)),                                  \\
                                     vsubq_u32(rex_pk_em_, vdupq_n_u32(0x1C000u)), rex_pk_den_);                \\
    rex_pk_h_ = vbslq_u32(rex_pk_big_, vdupq_n_u32(0x7FFFu), rex_pk_h_);                                        \\
    rex_pk_h_ = vorrq_u32(rex_pk_h_, vandq_u32(vshrq_n_u32(rex_pk_x_, 16), vdupq_n_u32(0x8000u)));             \\
    vst1_u16(&(dst).u16[(first)], vmovn_u32(rex_pk_h_));                                                        \\
    const uint32_t rex_pk_big0_ = vgetq_lane_u32(rex_pk_big_, 0);                                               \\
    (tmp).u32 = (vgetq_lane_u32(rex_pk_a_, 0) & 0xFFFF0000u) | (rex_pk_big0_ ? 0u : vgetq_lane_u32(rex_pk_m_, 0)); \\
    (vtmp).u8[0] = rex_pk_big0_ ? 0xFF : uint8_t(vgetq_lane_u32(rex_pk_e_, 0));                                 \\
  } while (0)
#else
#define REX_VPKD3D_F16_4_LANE(dst, src, first, tmp, vtmp, s)                                                     \\
  (tmp).u32 = ((src).u32[s] & 0x7FFFFFFF);                                                                      \\
  (vtmp).u8[0] = ((tmp).f32 != (tmp).f32) || ((tmp).f32 > 65504.0f) ? 0xFF : (((src).u32[s] & 0x7f800000) >> 23); \\
  (tmp).u16 = (vtmp).u8[0] != 0xFF ? (((src).u32[s] & 0x7FE000) >> 13) : 0x0;                                   \\
  (dst).u16[(first) + s] = (vtmp).u8[0] != 0xFF                                                                 \\
                               ? ((vtmp).u8[0] > 0x70 ? ((((vtmp).u8[0] - 0x70) << 10) + (tmp).u16)             \\
                                                      : (0x71 - (vtmp).u8[0] > 31                               \\
                                                             ? 0x0                                              \\
                                                             : ((0x400 + (tmp).u16) >> (0x71 - (vtmp).u8[0])))) \\
                               : 0x7FFF;                                                                        \\
  (dst).u16[(first) + s] |= (((src).u32[s] & 0x80000000) >> 16);
#define REX_VPKD3D_F16_4(dst, src, first, tmp, vtmp)          \\
  do {                                                        \\
    REX_VPKD3D_F16_4_LANE(dst, src, first, tmp, vtmp, 3)      \\
    REX_VPKD3D_F16_4_LANE(dst, src, first, tmp, vtmp, 2)      \\
    REX_VPKD3D_F16_4_LANE(dst, src, first, tmp, vtmp, 1)      \\
    REX_VPKD3D_F16_4_LANE(dst, src, first, tmp, vtmp, 0)      \\
  } while (0)
#endif
#endif
''' + END
ANCHOR = '#define REX_LOAD_U8(x)'


def collapse(m):
    ind, src, dst = m.group('ind'), m.group('src'), m.group('dst')
    first = int(m.group('d0'))
    if [int(m.group('d%d' % s)) for s in (3, 2, 1)] != [first + 3, first + 2, first + 1] or first not in (0, 2, 4):
        return m.group(0)
    return '%sREX_VPKD3D_F16_4(%s, %s, %d, temp, vTemp);\n' % (ind, dst, src, first)


def expand(m):
    ind, dst, src, first = m.group(1), m.group(2), m.group(3), int(m.group(4))
    return ''.join(LANE_TEXT.format(ind, src, s, dst, first + s) for s in (3, 2, 1, 0))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--gen', required=True)
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--restore', action='store_true')
    a = ap.parse_args()
    pchs = glob.glob(os.path.join(a.gen, '*_pch.h'))
    if len(pchs) != 1:
        sys.exit('ERROR (post-codegen patch): vpkd3d_neon: no single *_pch.h in %s' % a.gen)
    files = sorted(glob.glob(os.path.join(a.gen, '*_recomp.*.cpp')))

    def rewrite_file(path):
        text = open(path, encoding='utf-8').read()
        if a.restore:
            new, n = MACRO_USE.subn(expand, text)
        else:
            new = LANES.sub(collapse, text)
            n = len(MACRO_USE.findall(new)) - len(MACRO_USE.findall(text))
        if new != text and not a.check:
            open(path, 'w', encoding='utf-8', newline='\n').write(new)
        return n, new != text

    found = changed = 0
    for file_found, differs in file_pool.pool_map(rewrite_file, files):
        found += file_found
        changed += differs
    pch = pchs[0]
    text = open(pch, encoding='utf-8').read()
    if MARKER in text:
        start = text.index(MARKER)
        text = text[:start] + text[text.index(END, start) + len(END):]
    if not a.restore:
        if ANCHOR not in text:
            sys.exit('ERROR (post-codegen patch): vpkd3d_neon: no %s in %s' % (ANCHOR, pch))
        text = text.replace(ANCHOR, MACROS + ANCHOR, 1)
    if not a.check and text != open(pch, encoding='utf-8').read():
        open(pch, 'w', encoding='utf-8', newline='\n').write(text)
    print('vpkd3d_neon: %s %d vpkd3d128 FLOAT16_4 sites in %d files' % (
        'restored' if a.restore else 'NEON form at', found, changed))


if __name__ == '__main__':
    main()
