import os
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import hot_parts
import hot_shards


class HotShardsTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.src, self.hot = (os.path.join(temp.name, *part) for part in (('src', 'cpu'), ('hot',)))
        os.makedirs(os.path.join(self.src, 'hot'))
        os.makedirs(self.hot)
        self.put(self.src, 'banjo_hot_prelude.h', '#include "cpu/hot/a_overrides.h"\n#include "cpu/hot/b_overrides.h"\n')
        self.put(self.src, 'hot/a_overrides.h', 'GTAV_OVERRIDE(82000001, One)\nnamespace banjo::hand::n_82000009 {}\n')
        self.put(self.src, 'hot/b_overrides.h', 'bool f(&n_82000004::Native);\n')
        for name in range(1, 8):
            body = 'banjo::hand::n_82000009::Native(ctx, base);\n' if name == 6 else '\n'
            self.put(self.hot, f'n_8200000{name}.h', body)
        self.shards = [['82000001', '82000002', '82000003'], ['82000004', '82000005', '82000006', '82000007']]
        for k, names in enumerate(self.shards):
            self.put(self.hot, f'banjo_hot_bulk_{k}.inc', '// head\n' + ''.join(
                f'#include "n_{n}.h"\nBANJO_HOT_HOOK_BULK(sub_{n}, {n}, key, true, 9999, "x")\n' for n in names))
            own = 'bool g(&n_82000002::Native, &n_82000003::Native);\n' if k == 0 else ''
            self.put(self.src, f'banjo_hot_shard_{k}.cpp', f'// shard\n#define BANJO_HOT_COLD "x"\n#include "cpu/banjo_hot_prelude.h"\n'
                                                           f'{own}\n#include "hot/banjo_hot_bulk_{k}.inc"\n')

    def put(self, folder, name, text):
        with open(os.path.join(folder, name), 'w') as f:
            f.write(text)

    def test_a_shard_gets_the_overrides_of_its_copies(self):
        self.assertEqual(hot_shards.overrides(self.shards, self.hot, self.src),
                         [['cpu/hot/a_overrides.h'], ['cpu/hot/a_overrides.h', 'cpu/hot/b_overrides.h']])

    def test_an_override_away_from_its_copy_is_found(self):
        self.assertEqual(hot_shards.misplaced(self.shards, self.src), [])
        self.assertEqual(hot_shards.misplaced([self.shards[0][:2], ['82000003']], self.src), [('82000003', 0, 1)])

    def test_a_copy_without_a_place_always_gets_the_same(self):
        self.assertEqual(hot_shards.place('82000001', {'82000001': 7}, 12), 7)
        self.assertEqual(hot_shards.place('82000001', {'82000001': 12}, 12), hot_shards.place('82000001', {}, 12))

    def test_a_new_copy_comes_after_those_with_a_place(self):
        fixed = {'82000003': 0, '82000001': 0}
        self.assertEqual(hot_shards.queue(['82000001', '82000000', '82000003', '82000002'], fixed),
                         ['82000003', '82000001', '82000000', '82000002'])

    def test_the_list_keeps_the_places_it_has(self):
        path = os.path.join(self.hot, 'list.txt')
        hot_shards.write({'82000001': 0, '82000002': 1}, {'82000009': 1, '82000001': 0}, path)
        self.assertEqual(list(hot_shards.read(path).items()), [('82000001', 0), ('82000009', 1), ('82000002', 1)])

    def test_every_copy_is_in_one_part_and_stays_there(self):
        before = hot_parts.parts(self.src, self.hot, 5)
        for name in sum(self.shards, []):
            self.assertEqual(sum(f'BANJO_HOT_HOOK_BULK(sub_{name},' in part for part in before), 1)
        own = [part for part in before if 'bool g(' in part]
        self.assertEqual(len(own), 1)
        self.assertTrue(all(f'BANJO_HOT_HOOK_BULK(sub_8200000{n},' in own[0] for n in (2, 3)))
        self.assertLess(own[0].index('bool g('), own[0].index('BANJO_HOT_HOOK_BULK'))
        text = open(os.path.join(self.hot, 'banjo_hot_bulk_1.inc')).read()
        self.put(self.hot, 'banjo_hot_bulk_1.inc', text.replace('82000005, key, true', '82000005, key, false'))
        after = hot_parts.parts(self.src, self.hot, 5)
        self.assertEqual(sum(a != b for a, b in zip(before, after)), 1)

    def test_only_parts_with_overridden_copies_read_the_overrides(self):
        for part in hot_parts.parts(self.src, self.hot, 5):
            needs = any(f'"hot/n_8200000{n}.h"' in part for n in (1, 4, 6))
            self.assertEqual(hot_parts.NO_OVERRIDES not in part, needs)


if __name__ == '__main__':
    unittest.main()
