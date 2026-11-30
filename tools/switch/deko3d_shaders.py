import collections
import concurrent.futures
import os
import re
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import deko3d_glsl

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BUILD = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'build', 'mac')
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, 'build', 'deko3d')
SPIRV_CROSS = os.environ.get('SPIRV_CROSS', 'spirv-cross')
DXC = os.path.join(BUILD, 'tools', 'dxc')
HLSL = os.path.join(BUILD, 'census_hlsl')
STAGES = {'vert': 0, 'geom': 3, 'frag': 4, 'comp': 5}
ONLY = os.environ.get('ONLY', '')
UAM = os.environ.get('UAM', os.path.join(ROOT, 'build', 'uam-renut', 'b', 'uam'))
UBO_MAP = {5: 0, 6: 1, 7: 2}


STATIC_SPEC = [
    (re.compile(r'\(g_SpecConstants\(\) & \(SPEC_CONSTANT_TEXTURE_SIZE \| SPEC_CONSTANT_TEXTURE_SIZE_VERIFY\)\) == '
                r'SPEC_CONSTANT_TEXTURE_SIZE'), 'true'),
    (re.compile(r'g_SpecConstants\(\) & SPEC_CONSTANT_PLAIN_MOVES\b'), 'true'),
    (re.compile(r'g_SpecConstants\(\) & SPEC_CONSTANT_(TEXTURE_SIZE_VERIFY|REVERSE_Z|R11G11B10_NORMAL|BICUBIC_GI_FILTER|'
                r'ALPHA_TO_COVERAGE|KILL_SKIP)\b'), 'false'),
]
BUILTINS = [
    ('native_blit_vs', 'vert', 'native_blit.hlsl', 'vs_6_0', 'VSMain'),
    ('native_blit_ps', 'frag', 'native_blit.hlsl', 'ps_6_0', 'PSMain'),
    ('native_depth_ps', 'frag', 'native_blit.hlsl', 'ps_6_0', 'PSDepth'),
    ('native_resolve_ps', 'frag', 'native_blit.hlsl', 'ps_6_0', 'PSResolve'),
    ('native_depth_pack_ps', 'frag', 'native_blit.hlsl', 'ps_6_0', 'PSDepthPack'),
    ('native_digits_ps', 'frag', 'native_blit.hlsl', 'ps_6_0', 'PSDigits'),
    ('native_alpha_ps', 'frag', 'native_blit.hlsl', 'ps_6_0', 'PSAlpha'),
    ('native_diag_flat_ps', 'frag', 'native_blit.hlsl', 'ps_6_0', 'PSDiagFlat'),
    ('native_diag_const_ps', 'frag', 'native_blit.hlsl', 'ps_6_0', 'PSDiagConst'),
    ('native_rectlist_gs', 'geom', 'native_rectlist.hlsl', 'gs_6_0', 'main'),
    ('native_resolve_memory_cs', 'comp', 'native_memory.hlsl', 'cs_6_0', 'CSResolveToMemory'),
    ('native_menu_vs', 'vert', 'native_menu.hlsl', 'vs_6_0', 'VSMenu'),
    ('native_menu_ps', 'frag', 'native_menu.hlsl', 'ps_6_0', 'PSMenu'),
]


def to_glsl(name, stage, hlsl, profile, entry='main', defines=('GTAV_DEKO3D',), invert_y=False):
    spv = os.path.join(OUT, 'spv', name + '.spv')
    source = open(hlsl).read()
    for pattern, value in STATIC_SPEC:
        source = pattern.sub(value, source)
    hlsl = os.path.join(OUT, 'hlsl', name + '.hlsl')
    open(hlsl, 'w').write(source)
    args = [DXC, '-T', profile, '-E', entry, '-HV', '2021', '-all-resources-bound', '-spirv', '-fvk-use-dx-layout',
            '-Wno-ignored-attributes', '-Wno-logical-op-parentheses', '-Qstrip_debug', '-Fo', spv, hlsl]
    if invert_y:
        args.append('-fvk-invert-y')
    for d in defines:
        args += ['-D', d]
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode:
        return None, 'dxc: ' + r.stderr[-300:]
    vk = os.path.join(OUT, 'vk', name + '.vk.glsl')
    r = subprocess.run([SPIRV_CROSS, spv, '--version', '460', '--vulkan-semantics', '--relax-nan-checks', '--output', vk],
                       capture_output=True, text=True)
    if r.returncode:
        return None, 'spirv-cross: ' + (r.stderr or r.stdout)[-300:]
    src = open(vk).read()
    src = re.sub(r'layout\(set = 4, binding = (\d), std140\)',
                 lambda m: 'layout(set = %d, binding = 0, std140)' % (5 + int(m.group(1))), src)
    if 'layout(buffer_reference' not in src:
        src = re.sub(r'#extension GL_EXT_buffer_reference\w* : require\n', '', src)
    try:
        text, _ = deko3d_glsl.convert(src, stage, UBO_MAP, 'ids')
    except deko3d_glsl.Unsupported as e:
        return None, 'convert: ' + str(e)[:300]
    return text, None


def early(text):
    lines = text.split('\n')
    at = max(i for i, l in enumerate(lines) if l.startswith('#version') or l.startswith('#extension') or
             l.startswith('// banjo-dk') or l.startswith('#define dkh'))
    lines.insert(at + 1, 'layout(early_fragment_tests) in;')
    return '\n'.join(lines)


def game_shader(name):
    pixel = name.startswith('ps_')
    text, error = to_glsl(name, 'frag' if pixel else 'vert', os.path.join(HLSL, name + '.hlsl'),
                          'ps_6_0' if pixel else 'vs_6_0')
    if error:
        return name, error
    open(os.path.join(OUT, 'glsl', name + '.glsl'), 'w').write(text)
    if pixel and 'gl_FragDepth' not in text:
        open(os.path.join(OUT, 'glsl', name + '_early.glsl'), 'w').write(early(text))
    return name, None


def builtin_shader(item):
    name, stage, source, profile, entry = item
    text, error = to_glsl(name, stage, os.path.join(ROOT, 'gtav', 'src', 'native', 'shaders', source), profile, entry,
                          invert_y=stage == 'vert')
    if error:
        return name, error
    open(os.path.join(OUT, 'glsl', name + '.glsl'), 'w').write(text)
    return name, None


SDK_SPIRV = os.path.join(ROOT, 'sdk', 'src', 'ui', 'shaders', 'vulkan_spirv')
SDK_SHADERS = [
    ('native_fsr_vs', 'vert', 'guest_output_triangle_strip_rect_vs'),
    ('native_fsr_easu_ps', 'frag', 'guest_output_ffx_fsr_easu_ps'),
    ('native_fsr_rcas_ps', 'frag', 'guest_output_ffx_fsr_rcas_ps'),
    ('native_fsr_bilinear_ps', 'frag', 'guest_output_bilinear_ps'),
]


def heap_textures(src):
    """The SDK's present shaders (one texture and one sampler of their own set) on the renderer's descriptor heaps: the
    texture and sampler indices follow the shader's constants in the push block (rectangle at 0, constants at 16,
    indices at 32 and 36)."""
    block = re.search(r'layout\(push_constant, std430\) uniform (\w+)\n\{\n(.*?)\n\} (\w+);', src, re.S)
    members = [re.sub(r'layout\(offset = \d+\) ', '', line).strip() for line in block.group(2).split('\n')]
    if [m.split()[0] for m in members] == ['ivec2', 'float']:
        members.append('float dk_pad;')
    members = ['vec4 dk_rect;'] + members + ['uint dk_texture;', 'uint dk_sampler;']
    push = block.group(3)
    src = src.replace(block.group(0), 'layout(push_constant, std430) uniform %s\n{\n    %s\n} %s;' %
                      (block.group(1), '\n    '.join(members), push))
    texture = re.search(r'layout\(set = 0, binding = 0\) uniform texture2D (\w+);\n', src)
    sampler = re.search(r'layout\(set = 0, binding = 1\) uniform sampler (\w+);\n', src)
    src = src.replace(texture.group(0), 'layout(set = 0, binding = 0) uniform texture2D dk_T[];\n')
    src = re.sub(r'\b%s\b' % texture.group(1), 'dk_T[%s.dk_texture]' % push, src)
    if sampler:
        src = src.replace(sampler.group(0), 'layout(set = 3, binding = 0) uniform sampler dk_S[];\n')
        src = re.sub(r'\b%s\b' % sampler.group(1), 'dk_S[%s.dk_sampler]' % push, src)
    return src


def sdk_shader(item):
    name, stage, header = item
    body = open(os.path.join(SDK_SPIRV, header + '.h')).read()
    words = [int(w, 16) for w in re.findall(r'0x[0-9A-Fa-f]+', body[body.index('{'):body.rindex('}')])]
    spv = os.path.join(OUT, 'spv', name + '.spv')
    open(spv, 'wb').write(struct.pack('<%dI' % len(words), *words))
    vk = os.path.join(OUT, 'vk', name + '.vk.glsl')
    r = subprocess.run([SPIRV_CROSS, spv, '--version', '460', '--vulkan-semantics', '--relax-nan-checks', '--output', vk],
                       capture_output=True, text=True)
    if r.returncode:
        return name, 'spirv-cross: ' + (r.stderr or r.stdout)[-300:]
    src = open(vk).read()
    if stage == 'frag':
        src = heap_textures(src)
    try:
        text, _ = deko3d_glsl.convert(src, stage, UBO_MAP, 'ids')
    except deko3d_glsl.Unsupported as e:
        return name, 'convert: ' + str(e)[:300]
    open(os.path.join(OUT, 'glsl', name + '.glsl'), 'w').write(text)
    return name, None


def stage_of(name):
    if name.endswith('_gs'):
        return 'geom'
    if name.endswith('_cs'):
        return 'comp'
    return 'vert' if name.startswith('vs_') or name.endswith('_vs') else 'frag'


def compile_all():
    script = ('cd "$1/glsl" && ls | grep "^$2" | xargs -P %d -I{} sh -c \'n=$(basename {} .glsl); s=frag; '
              'case $n in vs_*|*_vs) s=vert;; *_gs) s=geom;; *_cs) s=comp;; esac; '
              '%s -s $s -o ../dksh/$n.dksh {} > ../dksh/$n.log 2>&1 || '
              'UAM_BANJO_FLAGS=0 %s -s $s -o ../dksh/$n.dksh {} > ../dksh/$n.log 2>&1 || true\'' %
              (int(os.environ.get('JOBS', '6')), UAM, UAM))
    uam = os.environ.get('UAM_RUN')
    if uam:
        subprocess.run(uam.split() + ['sh', '-c', script, 'sh', OUT, ONLY], check=True)
    else:
        subprocess.run(['sh', '-c', script, 'sh', OUT, ONLY], check=True)


def pack():
    made = 0
    fails = collections.Counter()
    for f in sorted(os.listdir(os.path.join(OUT, 'glsl'))):
        name = f[:-5]
        dksh = os.path.join(OUT, 'dksh', name + '.dksh')
        if not os.path.exists(dksh):
            log = open(os.path.join(OUT, 'dksh', name + '.log'), errors='replace').read()
            first = next((l for l in log.split('\n') if 'error' in l.lower()), log[:120])
            fails[re.sub(r'\d+:\d+\(\d+\): ', '', first)[:100]] += 1
            continue
        glsl = open(os.path.join(OUT, 'glsl', f), 'rb').read()
        code = open(dksh, 'rb').read()
        stage = STAGES[stage_of(name)]
        with open(os.path.join(OUT, 'dk', name + '.spv'), 'wb') as out:
            out.write(struct.pack('<4I', 0x334B4442, stage, len(glsl), len(code)))
            out.write(glsl)
            out.write(code)
        made += 1
    return made, fails


def main():
    for d in ('hlsl', 'spv', 'vk', 'glsl', 'dksh', 'dk'):
        os.makedirs(os.path.join(OUT, d), exist_ok=True)
    names = sorted(f[:-5] for f in os.listdir(HLSL) if re.match(r'(ps|vs)_[0-9A-F]{16}\w*\.hlsl$', f))
    names = [name for name in names if name.startswith(ONLY)]
    errors = collections.Counter()
    with concurrent.futures.ThreadPoolExecutor(int(os.environ.get('JOBS', '8'))) as pool:
        for name, error in pool.map(game_shader, names):
            if error:
                errors[re.sub(r'[0-9A-Fa-f]{6,}|\d+', 'N', error)[:120]] += 1
    for item in BUILTINS:
        if not item[0].startswith(ONLY):
            continue
        name, error = builtin_shader(item)
        if error:
            errors[name + ': ' + error[:100]] += 1
    for item in SDK_SHADERS:
        if not item[0].startswith(ONLY):
            continue
        name, error = sdk_shader(item)
        if error:
            errors[name + ': ' + error[:100]] += 1
    compile_all()
    made, fails = pack()
    print(f'{len(names)} shaders, {made} packed')
    for k, v in (errors + fails).most_common(10):
        print(f'  {v} {k}')


if __name__ == '__main__':
    main()
