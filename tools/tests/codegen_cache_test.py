import json
import os
import random
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, TOOLS)
import codegen_cache

STEPS = {
    'alone.py': '''
import glob, os, sys
gen = sys.argv[2]
word = open(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'app', 'config', 'word.txt')).read().strip()
for path in sorted(glob.glob(os.path.join(gen, '*_recomp.*.cpp'))):
    text = open(path).read()
    open(path, 'w').write(text.replace('red', word))
pch = os.path.join(gen, 'game_pch.h')
text = open(pch).read()
if 'ALONE' not in text:
    open(pch, 'w').write(text + '#define ALONE\\n')
''',
    'any.py': '''
import glob, os, sys
gen = sys.argv[2]
found = 0
for path in sorted(glob.glob(os.path.join(gen, '*_recomp.*.cpp'))):
    found |= 'isync' in open(path).read()
with open(os.path.join(gen, 'game_pch.h'), 'a') as f:
    f.write('#define ORDER %d\\n' % found)
''',
    'whole.py': '''
import glob, os, re, sys
gen = sys.argv[2]
paths = sorted(glob.glob(os.path.join(gen, '*_recomp.*.cpp')))
total = sum(open(p).read().count('blue') for p in paths)
os.makedirs(os.path.join(gen, 'hot'), exist_ok=True)
for path in paths:
    text = open(path).read()
    if 'copy' in text:
        n = re.search(r'recomp\\.(\\d+)', path).group(1)
        open(os.path.join(gen, 'hot', 'n_%s.h' % n), 'w').write('%s// %d blue in all\\n' % (text, total))
''',
    'hot.py': '''
import glob, os, sys
for path in sorted(glob.glob(os.path.join(sys.argv[2], 'hot', 'n_*.h'))):
    text = open(path).read()
    open(path, 'w').write(text.upper())
''',
    'hooks.py': '''
import glob, os, re, sys
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
named = set()
for d, _, names in os.walk(os.path.join(root, 'app', 'src')):
    for name in names:
        text = re.sub(r'//[^\\n]*', ' ', open(os.path.join(d, name)).read())
        named |= set(re.findall(r'82[0-9A-F]{6}', text))
for path in sorted(glob.glob(os.path.join(sys.argv[2], '*_recomp.*.cpp'))):
    text = open(path).read()
    new = re.sub(r'call_(82[0-9A-F]{6})', lambda m: ('hook_' if m.group(1) in named else 'call_') + m.group(1), text)
    if new != text:
        open(path, 'w').write(new)
''',
    'facts.py': '''
import glob, os, sys
from source_facts import fact
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
found = bool(fact(root, 'reads ctr')), bool(fact(root, 'sets lr')), os.path.exists(root + '/app/src/loose.h')
macros = ''.join(open(path).read() for path in sorted(glob.glob(root + '/app/src/cpu/*.h')))
if found[2]:
    macros += open(root + '/app/src/loose.h').read()
with open(os.path.join(sys.argv[2], 'game_pch.h'), 'a') as f:
    f.write('#define FACTS %s %d\\n' % (''.join('01'[one] for one in found), len(macros)))
''',
}
ORDER = ('hooks.py', 'alone.py', 'any.py', 'whole.py', 'hot.py', 'facts.py')
DRIVER = '''
import os, sys
sys.path.insert(0, os.path.join(os.getcwd(), 'tools'))
import codegen_cache
root = os.getcwd()
cache = codegen_cache.connect(root)
cache.tree.read_disk()
cache.tree.state = dict(cache.tree.disk)
cache.first = dict(cache.tree.state)
for n, tool in enumerate(%r, 1):
    cache.run(n, [os.path.join(root, 'tools', tool), '--gen', os.path.join(root, 'app', 'generated')])
cache.finish()
''' % (ORDER,)


@unittest.skipUnless(codegen_cache.zstd, 'needs compression.zstd')
class CacheTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.mkdtemp(prefix='codegen-cache-test-', dir=os.path.realpath(os.path.expanduser('~/Library/Caches'))
                                     if os.path.isdir(os.path.expanduser('~/Library/Caches')) else None)
        self.addCleanup(shutil.rmtree, self.temp)
        self.sources = {'app/config/word.txt': 'green', 'app/src/a.cpp': 'REX_HOOK(sub_82000010) {}\n', 'app/CMakeLists.txt': '',
                        'sdk/src/b.cpp': 'int b;\n', 'sdk/include/c.h': 'int c;\n', 'app/src/cpu/d.h': '#define D 1\n'}
        self.game = {f'game_recomp.{n}.cpp': f'red {n} blue call_820000{n:02X}\n' + ('copy\n' if n % 3 == 0 else '')
                     for n in range(12)}
        self.game['game_pch.h'] = '#pragma once\n'

    def root(self, name):
        root = os.path.join(self.temp, name)
        shutil.rmtree(root, ignore_errors=True)
        os.makedirs(os.path.join(root, 'tools'))
        for tool in ('codegen_cache.py', 'codegen_signature.py', 'codegen_trace.py', 'import_reads.py', 'source_facts.py'):
            shutil.copy(os.path.join(TOOLS, tool), os.path.join(root, 'tools', tool))
        for tool, text in STEPS.items():
            self.put(os.path.join(root, 'tools', tool), text)
        if os.path.exists(os.path.join(self.temp, 'local.json')):
            shutil.copy(os.path.join(self.temp, 'local.json'), os.path.join(root, 'tools', 'post_codegen_local.json'))
        for path, text in [*self.sources.items(), *((f'app/generated/{n}', t) for n, t in self.game.items())]:
            os.makedirs(os.path.dirname(os.path.join(root, path)), exist_ok=True)
            self.put(os.path.join(root, path), text)
        return root

    def put(self, path, text):
        with open(path, 'w') as f:
            f.write(text)

    def tree(self, root):
        found = {}
        for folder, _, names in os.walk(os.path.join(root, 'app', 'generated')):
            for name in names:
                path = os.path.join(folder, name)
                with open(path) as f:
                    found[os.path.relpath(path, root)] = f.read()
        return found

    def python(self, root, *args):
        env = dict(os.environ, CODEGEN_CACHE=os.path.join(self.temp, 'cache'), PYTHONDONTWRITEBYTECODE='1')
        result = subprocess.run([sys.executable, *args], cwd=root, env=env, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def cached(self, root='cached'):
        root = self.root(root)
        out = self.python(root, '-c', DRIVER)
        return self.tree(root), {line.split()[3]: line.split(' ', 5)[-1] for line in out.splitlines() if ': step #' in line}

    def plain(self):
        root = self.root('plain')
        for tool in ORDER:
            self.python(root, os.path.join(root, 'tools', tool), '--gen', os.path.join(root, 'app', 'generated'))
        return self.tree(root)

    def audit(self):
        self.cached()
        root = os.path.join(self.temp, 'cached')
        self.python(root, os.path.join(root, 'tools', 'codegen_cache.py'), '--audit')
        shutil.copy(os.path.join(root, 'tools', 'post_codegen_local.json'), os.path.join(self.temp, 'local.json'))
        with open(os.path.join(self.temp, 'local.json')) as f:
            return json.load(f)

    def test_same_as_plain_and_taken_again(self):
        self.assertEqual(self.cached()[0], self.plain())
        tree, how = self.cached()
        self.assertEqual(tree, self.plain())
        self.assertTrue(all(h.startswith('cached') for h in how.values()), how)

    def test_another_copy_takes_the_results(self):
        self.cached()
        tree, how = self.cached('elsewhere')
        self.assertEqual(tree, self.plain())
        self.assertTrue(all(h.startswith('cached') for h in how.values()), how)

    def test_audit_tells_the_tools_apart(self):
        self.assertEqual(set(self.audit()), {'alone.py', 'any.py', 'hooks.py', 'hot.py'})

    def test_only_the_changed_file_is_done_again(self):
        self.audit()
        self.cached()
        self.game['game_recomp.4.cpp'] = 'red four blue call_82000010\n'
        tree, how = self.cached()
        self.assertEqual(tree, self.plain())
        self.assertTrue(how['alone.py'].startswith('1 files'), how)

    def test_a_header_that_depends_on_every_file(self):
        self.audit()
        self.cached()
        self.game['game_recomp.5.cpp'] += 'isync\n'
        self.assertEqual(self.cached()[0], self.plain())
        self.game['game_recomp.5.cpp'] = self.game['game_recomp.5.cpp'].replace('isync\n', '')
        self.assertEqual(self.cached()[0], self.plain())

    def test_a_changed_input_and_a_changed_tool(self):
        self.audit()
        self.cached()
        self.sources['app/config/word.txt'] = 'black'
        self.assertEqual(self.cached()[0], self.plain())
        text = STEPS['alone.py']
        self.addCleanup(STEPS.__setitem__, 'alone.py', text)
        STEPS['alone.py'] = text.replace("'red'", "'blue'")
        tree, how = self.cached()
        self.assertEqual(tree, self.plain())
        self.assertTrue(how['alone.py'].startswith('run'), how)
        self.assertTrue(how['hooks.py'].startswith('cached'), how)

    def test_a_source_counts_only_by_the_addresses_it_names(self):
        self.audit()
        self.cached()
        self.sources['app/src/a.cpp'] += 'int unrelated;\n'
        self.assertTrue(self.cached()[1]['hooks.py'].startswith('cached'))
        self.sources['app/src/new.cpp'] = 'REX_HOOK(sub_82000003) {}\n'
        tree, how = self.cached()
        self.assertEqual(tree, self.plain())
        self.assertTrue(how['hooks.py'].startswith('run'), how)

    def facts(self):
        tree, how = self.cached()
        self.assertEqual(tree, self.plain())
        return how['facts.py']

    def test_a_step_that_names_its_facts_runs_only_when_an_answer_changes(self):
        self.cached()
        for name, text in (('app/src/a.cpp', 'REX_HOOK(sub_82000003) { Call(sub_82000004); }\n'), ('app/src/new.cpp', 'int unrelated;\n'),
                           ('app/src/new.cpp', 'ctx.ctr.u32 = 1; ctx.lr = ctx.lr;\n')):
            self.sources[name] = text
            self.assertTrue(self.facts().startswith('cached'), name)
        for name, text in (('app/src/new.cpp', 'int n = ctx.ctr.u32;\n'), ('app/src/new.cpp', 'ctx.lr = stack[2];\n'),
                           ('app/src/cpu/d.h', '#define D 10\n'), ('app/src/cpu/e.h', '#define E\n')):
            self.sources[name] = text
            self.assertTrue(self.facts().startswith('run'), name)

    def test_a_source_nobody_watches_is_not_trusted(self):
        self.sources['app/src/loose.h'] = 'int loose;\n'
        self.cached()
        self.assertTrue(self.facts().startswith('run'))
        self.sources['app/src/loose.h'] = 'int looser;\n'
        self.assertTrue(self.facts().startswith('run'))

    def test_copies_come_and_go(self):
        self.audit()
        self.cached()
        self.game['game_recomp.3.cpp'] = 'red 3 blue\n'
        self.game['game_recomp.4.cpp'] = 'red 4 blue\ncopy\n'
        self.assertEqual(self.cached()[0], self.plain())

    def test_random_edits(self):
        self.audit()
        rng = random.Random(7)
        for _ in range(6):
            for name in rng.sample(sorted(self.game)[1:], rng.randint(1, 6)):
                self.game[name] = ' '.join(rng.choice(['red', 'blue', 'copy', 'isync', 'call_82000010', 'x']) for _ in range(6)) + '\n'
            self.sources['app/src/a.cpp'] = f'REX_HOOK(sub_820000{rng.randint(0, 16):02X}) {{}}\n'
            self.game['game_pch.h'] = '#pragma once\n'
            self.assertEqual(self.cached()[0], self.plain())

    def test_a_damaged_blob_is_noticed(self):
        self.cached()
        blobs = os.path.join(self.temp, 'cache', 'blobs')
        for folder, _, names in os.walk(blobs):
            for name in names:
                self.put(os.path.join(folder, name), 'broken')
        root = self.root('cached')
        env = dict(os.environ, CODEGEN_CACHE=os.path.join(self.temp, 'cache'))
        result = subprocess.run([sys.executable, '-c', DRIVER], cwd=root, env=env, capture_output=True, text=True)
        self.assertIn('Broken', result.stderr)


if __name__ == '__main__':
    unittest.main()
