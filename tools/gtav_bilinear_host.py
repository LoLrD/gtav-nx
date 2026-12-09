#!/usr/bin/env python3
import argparse
import os
import re

HDR_SHADERS = ('ps_c3525981588539c8.hlsl', 'ps_8af75f59e0f9546c.hlsl', 'ps_08aef5d6a4ecfd99.hlsl',
               'ps_77750379b239a5f6.hlsl', 'ps_bf43dd85202bd8cc.hlsl', 'ps_e5d09dab2b87a5f2.hlsl')
HDR_SCALE = 'min(renutTextureScale(HDRSampler_Texture2DDescriptorIndex), 1.0)'
WEIGHTS_RE = re.compile(r'getWeights2D\(HDRSampler_Texture2DDescriptorIndex, HDRSampler_SamplerDescriptorIndex, '
                        r'(r\d+\.xy), float2\(0, 0\)\)')
WEIGHTS_REPLACE = (r'getWeights2D(HDRSampler_Texture2DDescriptorIndex, HDRSampler_SamplerDescriptorIndex, '
                   rf'\1 * {HDR_SCALE}, float2(0, 0))')
TAP_RE = re.compile(r'(tfetch2D\(HDRSampler_Texture2DDescriptorIndex, \(HDRSampler_SamplerDescriptorIndex \+ 2\), '
                    r'r\d+\.xy, )(float2\(-?0\.5, -?0\.5\))')
HDR_TAPS = 4
BLIT_SHADERS = {'ps_5d5b145628b1e0de.hlsl': 1, 'ps_696cbafaa44d5e41.hlsl': 1,
                'ps_690384c4d1e64aee.hlsl': 2, 'ps_2059e4879c56f834.hlsl': 2}
BLIT_SCALE = 'min(renutTextureScale(TransparentSrcMapSampler_Texture2DDescriptorIndex), 1.0)'
TEXEL_DEFINE_RE = re.compile(r'^#define TexelSize g_C\((\d+)\)$', re.M)
TEXEL_DEFINE_REPLACE = rf'#define TexelSize (g_C(\1) * float4(1.0 / {BLIT_SCALE}, 1.0 / {BLIT_SCALE}, {BLIT_SCALE}, {BLIT_SCALE}))'
SCREEN_TEXEL_RE = re.compile(r'globalScreenSize\.([zw]+)\b')
SCREEN_SIZE_RE = re.compile(r'globalScreenSize\.[xyzw]*[xy]')
SCREEN_SCALE = 'min(g_ResolutionScale, 1.0)'
WATER_SHADER = 'ps_5a4e1488e8b6fb6a.hlsl'
WATER_SCALE = 'min(renutTextureScale(LinearSampler_Texture2DDescriptorIndex), 1.0)'
WATER_TAP_RE = re.compile(r'(tfetch2D\(LinearSampler_Texture2DDescriptorIndex, \(LinearSampler_SamplerDescriptorIndex \+ 2\), '
                          r'r\d+\.xy, )(float2\(-?0\.5, -?0\.5\))')
WATER_TAPS = 2


def rewrite(folder, name, edit):
    path = os.path.join(folder, name)
    text = open(path, encoding='utf-8').read()
    open(path, 'w', encoding='utf-8', newline='\n').write(edit(name, text))


def hdr(name, text):
    text, weights = WEIGHTS_RE.subn(WEIGHTS_REPLACE, text)
    text, taps = TAP_RE.subn(rf'\1\2 / {HDR_SCALE}', text)
    if weights != 1 or taps != HDR_TAPS:
        raise SystemExit(f'gtav_bilinear_host: {name}: {weights} weights and {taps} taps, 1 and {HDR_TAPS} expected')
    return text


def blit(name, text):
    if SCREEN_SIZE_RE.search(text):
        raise SystemExit(f'gtav_bilinear_host: {name}: reads the screen size')
    text, defines = TEXEL_DEFINE_RE.subn(TEXEL_DEFINE_REPLACE, text)
    text, steps = SCREEN_TEXEL_RE.subn(rf'(globalScreenSize / {SCREEN_SCALE}).\1', text)
    if defines != 1 or steps != BLIT_SHADERS[name]:
        raise SystemExit(f'gtav_bilinear_host: {name}: {defines} texel sizes and {steps} screen texels, '
                         f'1 and {BLIT_SHADERS[name]} expected')
    return text


def water(name, text):
    text, taps = WATER_TAP_RE.subn(rf'\1\2 / {WATER_SCALE}', text)
    if taps != WATER_TAPS:
        raise SystemExit(f'gtav_bilinear_host: {name}: {taps} taps, {WATER_TAPS} expected')
    return text


def main():
    ap = argparse.ArgumentParser(description="GTA V: hand-made bilinear filters on the host's texel grid")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    for name in HDR_SHADERS:
        rewrite(folder, name, hdr)
    for name in BLIT_SHADERS:
        rewrite(folder, name, blit)
    rewrite(folder, WATER_SHADER, water)
    print(f'gtav_bilinear_host: {len(HDR_SHADERS) + len(BLIT_SHADERS) + 1} shaders rewritten')


if __name__ == '__main__':
    main()
