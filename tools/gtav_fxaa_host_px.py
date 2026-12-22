#!/usr/bin/env python3
import argparse
import os
import re

DEFINE = '#define rcpFrame g_C(190)\n'
DEFINE_HOST = '#define rcpFrame (g_C(190) / g_ResolutionScale)\n'
BYPASS = ('#ifdef __spirv__\n[[vk::constant_id(930)]] const uint g_gtavNoFxaa = 0;\n#else\n'
          'static const uint g_gtavNoFxaa = 0;\n#endif\n')
NO_EDGE = '\tp0 = r5.x != 0.0;\n'
NO_EDGE_OR_BYPASS = '\tp0 = or(g_gtavNoFxaa != 0, r5.x != 0.0);\n'
CORNER_RE = re.compile(r'(tfetch2DLevel\(BackBufferSampler_Texture2DDescriptorIndex, BackBufferSampler_SamplerDescriptorIndex, '
                       r'r\d+\.xy, )(float2\((-?0\.5), (-?0\.5)\))(, 0\.0\)\.w;)')
SHADERS = 2
CORNERS = 4


def rewrite(text):
    if text.count(DEFINE) != 1:
        return text, 0
    text, corners = CORNER_RE.subn(lambda m: f'{m.group(1)}{m.group(2)} / g_ResolutionScale{m.group(5)}', text)
    if corners != CORNERS:
        raise SystemExit(f'gtav_fxaa_host_px: {corners} corner fetches, not {CORNERS}')
    if text.count(NO_EDGE) != 1:
        raise SystemExit(f'gtav_fxaa_host_px: {text.count(NO_EDGE)} edge tests, not 1')
    return text.replace(DEFINE, DEFINE_HOST + BYPASS).replace(NO_EDGE, NO_EDGE_OR_BYPASS), 1


def main():
    ap = argparse.ArgumentParser(description="GTA V: the FXAA pass's texel steps in host pixels, and constant 930, "
                                             "with which the pass finds no edge and returns its centre sample")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    shaders = []
    for name in sorted(os.listdir(folder)):
        if not name.startswith('ps_'):
            continue
        path = os.path.join(folder, name)
        text = open(path, encoding='utf-8').read()
        text, count = rewrite(text)
        if count:
            open(path, 'w', encoding='utf-8', newline='\n').write(text)
            shaders.append(name)
    if len(shaders) != SHADERS:
        raise SystemExit(f'gtav_fxaa_host_px: {len(shaders)} shaders, not {SHADERS}: {shaders}')
    print(f'gtav_fxaa_host_px: {", ".join(shaders)} rewritten')


if __name__ == '__main__':
    main()
