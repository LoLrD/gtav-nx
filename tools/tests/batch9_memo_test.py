import os
import random
import re
import shutil
import sys
import tempfile
import unittest
import unittest.mock

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
RULES = tempfile.mkdtemp(prefix='memo_rules_')
os.environ['RENUT_CODEGEN_BATCH9_RULES'] = RULES
os.environ['PYTHONHASHSEED'] = '0'
sys.path.insert(0, TOOLS)
import batch9_memo as memo  # noqa: E402
import codegen_batch9 as step  # noqa: E402

HEAD = '''import glob, os, re, sys
from batch9_tables import once
def rd(p): return open(p, encoding='utf-8', newline='').read()
def wr(p, s): open(p, 'w', encoding='utf-8', newline='').write(s)
def HOT(root): return sorted(glob.glob(root + '/app/generated/hot/n_*.h'))
PCH = lambda root: root + '/app/generated/renut_pch.h'
def called(s): return re.findall(r'call ([0-9A-F]{8});', s)
def number(s): return int(re.search(r'n = (\\d+);', s)[1])
'''
A = HEAD + '''
def i1_double(root):
    n = 0
    for p in HOT(root):
        s = rd(p); t = re.sub(r'twice (\\d+);', lambda m: 'n = %d;' % (2 * int(m[1])), s); n += s != t
        if s != t: wr(p, t)
    print('i1_double: %d places' % n)
def i2_ask(root):
    T = once('numbers', lambda: {p[-10:-2]: number(rd(p)) for p in EVERY(root)})
    for p in HOT(root):
        s = rd(p); t = re.sub(r'call ([0-9A-F]{8});', lambda m: 'call %s; // %s' % (m[1], T.get(m[1], '-')), s)
        if s != t: wr(p, t)
def i3_always(root): wr(PCH(root), rd(PCH(root)) + '#define THREE 3\\n')
def i4_where_there_is_one(root):
    n = 0
    for p in HOT(root):
        s = rd(p); t = s.replace('rare;', 'RARE(4);'); n += s != t
        if s != t: wr(p, t)
    if n: wr(PCH(root), rd(PCH(root)) + '#define RARE(x) x\\n')
def i5_the_header_says(root):
    k = 'RARE' in rd(PCH(root))
    for p in HOT(root): wr(p, rd(p) + '// %s\\n' % k)
'''
B = HEAD + '''
def i6_size(root):
    T = once('sizes', lambda: {p[-10:-2]: len(rd(p)) for p in EVERY(root)})
    for p in HOT(root):
        s = rd(p)
        for x in called(s): s += '// %s has %d\\n' % (x, T[x]) if x in T else ''
        wr(p, s)
def i7_the_list(root):
    L = rd(root + '/app/list.txt').split()
    for p in HOT(root):
        if p[-10:-2] in L: wr(p, rd(p) + '// listed\\n')
def i8_fails(root):
    for p in HOT(root):
        s = rd(p); wr(p, s + '// eight\\n')
        if 'broken;' in s: raise ValueError(p)
def i9_natives(root):
    T = once('natives', lambda: dict(l.split() for l in rd(root + '/app/natives.txt').splitlines()))
    for p in HOT(root):
        s = rd(p); a = [T[x] for x in called(s) if x in T]
        if a: wr(p, s + '// natives %s\\n' % a)
'''
LATE = HEAD + '''
def i1_first(root):
    for p in HOT(root): wr(p, rd(p) + '// one\\n')
def i2_late(root):
    T = once('numbers', lambda: {p[-10:-2]: number(rd(p)) for p in HOT(root)}, True)
    for p in HOT(root): wr(p, rd(p) + '// %d\\n' % T.get(p[-10:-2], 0))
'''
ORDER = 'i1 a\ni2 a all\ni3 a cut\ni4 a\ni5 a\ni6 b all\ni7 b cut\ni8 b\ni9 b asks\n'
NAMES = ['820000%02X' % (16 * k) for k in range(12)]


def put(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', newline='\n') as f:
        f.write(text)


class Memo(unittest.TestCase):
    def setUp(self):
        self.tmp = os.path.realpath(tempfile.mkdtemp(prefix='memo_'))
        self.cache = self.tmp + '/cache'
        self.root = self.tmp + '/tree'
        self.rules(A, B, ORDER)
        self.text = {x: 'n = %d;\ncall %s;\n' % (k, NAMES[(k + 1) % len(NAMES)]) for k, x in enumerate(NAMES)}
        self.text[NAMES[2]] += 'rare;\n'
        self.text[NAMES[7]] += 'rare;\n'
        self.other = {'app/generated/renut_pch.h': '#pragma once\n', 'app/list.txt': NAMES[4] + '\n', 'app/natives.txt': '%s abc\n' % NAMES[5]}
        self.said = []

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def rules(self, a, b, order):
        for name, text in (('a.py', a), ('b.py', b), ('order.txt', order)):
            put(f'{RULES}/{name}', text)
        step.ORDER[:] = [line.split() for line in order.splitlines()]

    def run_both(self, jobs=1, root=None):
        root = root or self.root
        shutil.rmtree(root, ignore_errors=True)
        for x, text in self.text.items():
            put(f'{root}/app/generated/hot/n_{x}.h', text)
        for name, text in self.other.items():
            put(f'{root}/{name}', text)
        self.said = []
        right = step.run_all(root, step.chosen(), 1, lambda *_: None)
        found = memo.run_all(root, step.chosen(), jobs, self.cache, self.said.append)
        self.assertEqual(found, right, '\n'.join(self.said))
        return int(re.match(r'codegen_batch9: (\d+) of (\d+)', self.said[-1])[1])

    def whole(self):
        return len(self.text) * len(memo.parts(step.chosen()))

    def test_nothing_changed(self):
        self.assertEqual(self.run_both(), 0)
        self.assertEqual(self.run_both(), self.whole())
        self.assertEqual(self.run_both(3), self.whole())

    def test_one_copy_changed(self):
        self.run_both(3)
        self.text[NAMES[3]] = self.text[NAMES[3]].replace('n = 3;', 'n = 33;')
        self.assertEqual(self.run_both(3), self.whole() - 14, 'it, who calls it, and who asks for the size of that one')
        self.text[NAMES[3]] = self.text[NAMES[3]].replace('n = 33;', 'n = 3;')
        self.assertEqual(self.run_both(3), self.whole(), 'both texts are kept')

    def test_another_folder(self):
        self.run_both()
        os.rename(self.cache, self.cache + '-moved')
        self.cache += '-moved'
        with unittest.mock.patch.dict(os.environ, {'CODEGEN_CACHE': self.tmp + '/anywhere'}):
            memo.asked_env.cache_clear()
            self.assertEqual(self.run_both(root=self.tmp + '/elsewhere/tree'), self.whole())
        memo.asked_env.cache_clear()

    def test_the_last_rare_place_goes(self):
        self.run_both()
        for x in (NAMES[2], NAMES[7]):
            self.text[x] = self.text[x].replace('rare;\n', '')
            self.run_both()
        self.assertFalse([s for s in self.said if 'RARE' in s])
        self.text[NAMES[9]] += 'rare;\n'
        self.run_both()

    def test_a_rare_place_that_a_table_decides(self):
        rare = A.replace("t = s.replace('rare;', 'RARE(4);')", "t = s.replace('rare;', 'RARE(4);') if '// 9' in s else s")
        self.rules(rare, B, 'i1 a\ni2 a all\ni4 a\ni5 a\n')
        for x in (NAMES[2], NAMES[7]):
            self.text[x] = self.text[x].replace('rare;\n', '')
        self.text[NAMES[0]] += 'rare;\n'
        self.text[NAMES[1]] = 'n = 9;\n'
        self.run_both()
        self.text[NAMES[1]] = 'n = 8;\n'
        self.run_both()
        self.text[NAMES[3]] = 'n = 4;\n'
        self.run_both()
        self.text[NAMES[1]] = 'n = 9;\n'
        self.run_both()

    def test_a_file_the_rules_open(self):
        self.run_both()
        self.other['app/list.txt'] = NAMES[6] + '\n'
        self.assertEqual(self.run_both(), self.whole() - len(self.text) - 2, 'one stretch opens it, and two copies are not what they were')

    def test_a_table_from_a_file(self):
        self.run_both()
        self.other['app/natives.txt'] = '%s abc\n%s def\n' % (NAMES[5], NAMES[8])
        self.assertEqual(self.run_both(), self.whole() - 1, 'one copy calls it')

    def test_the_header_changed(self):
        self.run_both()
        self.other['app/generated/renut_pch.h'] += '#define MORE\n'
        self.assertEqual(self.run_both(), self.whole() - len(self.text))

    def test_a_rule_changed(self):
        self.run_both()
        self.rules(A, B.replace('// listed', '// on the list'), ORDER)
        self.assertGreaterEqual(self.run_both(), 3 * len(self.text), 'the stretches of the other file stay')

    def test_copies_come_and_go(self):
        self.run_both()
        gone = self.text.pop(NAMES[5])
        self.run_both()
        self.text[NAMES[5]] = gone
        self.text['82000F00'] = 'twice 5;\ncall 82000030;\n'
        self.run_both()

    def test_a_rule_that_fails(self):
        self.run_both()
        self.text[NAMES[1]] += 'broken;\n'
        self.run_both(3)
        self.assertTrue(any('TAKEN BACK' in s for s in self.said))
        self.run_both(3)
        self.text[NAMES[1]] = self.text[NAMES[1]].replace('broken;\n', '')
        self.run_both(3)

    def test_a_table_asked_too_late(self):
        self.rules(LATE, B, 'i1 a\ni2 a\n')
        self.run_both()
        self.assertTrue(any('order.txt does not say so' in s for s in self.said))
        self.assertEqual(self.run_both(), 0)

    def test_a_damaged_record(self):
        self.run_both()
        for name in os.listdir(self.cache):
            with open(f'{self.cache}/{name}', 'r+b') as f:
                f.seek(-9, os.SEEK_END)
                f.write(b'?')
        self.assertEqual(self.run_both(), 0)

    def test_many_changes(self):
        dice = random.Random(5)
        for turn in range(40):
            for _ in range(dice.randrange(3)):
                x = dice.choice(sorted(self.text))
                what = dice.randrange(7)
                if what == 0:
                    self.text[x] = re.sub(r'(n =|twice) \d+;', '%s %d;' % (dice.choice(('n =', 'twice')), dice.randrange(5)), self.text[x])
                elif what == 1:
                    self.text[x] = re.sub(r'call \w+;', 'call %s;' % dice.choice(NAMES), self.text[x])
                elif what == 2:
                    self.text[x] = self.text[x].replace('rare;\n', '') if 'rare' in self.text[x] else self.text[x] + 'rare;\n'
                elif what == 3:
                    self.other['app/list.txt'] = ' '.join(dice.sample(NAMES, 2))
                elif what == 4:
                    self.other['app/natives.txt'] = ''.join('%s v%d\n' % (y, dice.randrange(2)) for y in dice.sample(NAMES, 3))
                elif what == 5 and len(self.text) > 6:
                    del self.text[x]
                elif what == 6:
                    self.text['82000F%02X' % (16 * dice.randrange(4))] = 'n = 1;\ncall %s;\n' % dice.choice(NAMES)
            self.run_both(dice.choice((1, 1, 2, 3)))


if __name__ == '__main__':
    try:
        unittest.main(verbosity=2)
    finally:
        shutil.rmtree(RULES, ignore_errors=True)
