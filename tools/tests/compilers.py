import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEVKIT = ('/opt/devkitpro/devkitA64/bin/aarch64-none-elf-%s', 'C:/devkitPro/devkitA64/bin/aarch64-none-elf-%s.exe')
HOST = os.environ.get('CXX') or shutil.which('clang++') or shutil.which('g++') or 'C:/devkitPro/msys2/clang64/bin/clang++.exe'
STATIC = ['-static'] if os.name == 'nt' else []
RUN_ENV = dict(os.environ, PATH=os.path.dirname(HOST) + os.pathsep + os.environ['PATH'])
UAM = os.path.join(ROOT, 'out', 'deko3d_tools', 'uam-build', 'uam.exe' if os.name == 'nt' else 'uam')
GLSL = os.path.join(ROOT, 'out', 'deko3d_shaders', 'glsl_opt')
GENERATED = os.path.join(ROOT, 'app', 'generated', 'renut_init.cpp')


def switch(tool):
    return shutil.which('aarch64-none-elf-' + tool) or next((path % tool for path in DEVKIT if os.path.isfile(path % tool)), '')


GXX = os.environ.get('DEVKITA64_GXX') or switch('g++')
OBJDUMP = switch('objdump')
NO_SWITCH = 'no devkitA64 g++ here (run it in the build image, or set DEVKITA64_GXX)'


def given(test, *defaults):
    args = [arg for arg in sys.argv[1:] if not arg.startswith('--')]
    missing = [os.path.relpath(path, ROOT) for path in defaults if not os.path.exists(path)]
    if not args and missing:
        print(f'{test}: left out: this copy has no {" and no ".join(missing)} (or name it on the command line)')
        sys.exit(0)
    return args or list(defaults)
