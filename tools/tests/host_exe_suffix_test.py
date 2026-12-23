"""Port 956 (hydro-thunder-nx 92606f50): the PC tools of the build and of two scripts on a host that is not Windows.

  - app/cmake/banjo_renut_gpu.cmake: spirv-cross and uam get ".exe" only when CMAKE_HOST_WIN32; the variable is set in both branches before it is used;
  - tools/nvir_equiv.py: uam.exe on Windows, uam elsewhere (the module is imported with os.name as the host's and the other one);
  - tools/pgo_merge.py: the gcov tool of $GCOV_TOOL, else devkitPro's of the Linux image or of Windows, else the PATH's.
Run: python tools/tests/host_exe_suffix_test.py
"""
import os
import re
import types
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def read(*p):
    with open(os.path.join(ROOT, *p), encoding='utf-8', newline='') as f:
        return f.read().replace('\r\n', '\n')


class HostExe(unittest.TestCase):
    def test_cmake(self):
        t = read('app', 'cmake', 'banjo_renut_gpu.cmake')
        a = t.index('if(CMAKE_HOST_WIN32)\n        set(_banjo_host_exe ".exe")')
        self.assertIn('else()\n        set(_banjo_host_exe "")\n    endif()', t[a:a + 200])
        self.assertLess(a, t.index('spirv-cross${_banjo_host_exe}'))
        self.assertLess(a, t.index('uam${_banjo_host_exe}'))
        self.assertNotIn('spirv-cross.exe', t)
        self.assertNotIn('uam.exe"', t)

    def test_nvir_equiv(self):
        t = read('tools', 'nvir_equiv.py')
        self.assertRegex(t, r"UAM = os\.path\.join\(ROOT, 'out', 'deko3d_tools', 'uam-build', 'uam\.exe' if os\.name == 'nt' else 'uam'\)")

    def test_pgo_merge(self):
        m = re.search(r"TOOL = (os\.environ\.get\('GCOV_TOOL'\) or next\(.*?\))\n\n", read('tools', 'pgo_merge.py'), re.S)
        self.assertIsNotNone(m)
        linux, windows = ('/opt/devkitpro/devkitA64/bin/aarch64-none-elf-gcov-tool',
                          'C:/devkitPro/devkitA64/bin/aarch64-none-elf-gcov-tool.exe')

        def tool(there, environ=(), on_path=None):
            fake_os = types.SimpleNamespace(environ=dict(environ), path=types.SimpleNamespace(exists=lambda p: p in there))
            return eval(m.group(1), {'os': fake_os, 'shutil': types.SimpleNamespace(which=lambda name: on_path)})
        self.assertEqual(tool({linux}), linux)
        self.assertEqual(tool({windows}), windows)
        self.assertEqual(tool({linux}, {'GCOV_TOOL': '/x/gcov-tool'}), '/x/gcov-tool')
        self.assertEqual(tool((), on_path='/y/aarch64-none-elf-gcov-tool'), '/y/aarch64-none-elf-gcov-tool')
        self.assertEqual(tool(()), 'aarch64-none-elf-gcov-tool')


if __name__ == '__main__':
    unittest.main()
