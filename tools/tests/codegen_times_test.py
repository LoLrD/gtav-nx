import os
import sys
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import codegen_times

NORM = {'jobs': 10, 'steps': {'long': 40, 'short': 1}}


class CodegenTimesTest(unittest.TestCase):
    def slow(self, times, jobs=10, load=0):
        _, _, _, slow, new = codegen_times.compare(times, NORM, jobs, load)
        return [name for name, *_ in slow], [name for name, *_ in new]

    def test_a_step_well_over_its_norm_is_slow(self):
        self.assertEqual(self.slow([('long', 'run', 70), ('short', 'run', 5)]), (['long'], []))
        self.assertEqual(self.slow([('long', 'run', 55)]), ([], []))

    def test_what_came_from_the_cache_is_not_compared(self):
        self.assertEqual(self.slow([('long', 'cached', 70), ('other', '3 files', 70)]), ([], []))

    def test_fewer_processes_and_a_busy_machine_take_longer(self):
        self.assertEqual(self.slow([('long', 'run', 100)], jobs=5), ([], []))
        self.assertEqual(self.slow([('long', 'run', 100)], load=2 * os.cpu_count()), ([], []))

    def test_a_long_step_without_a_norm_is_named(self):
        self.assertEqual(self.slow([('other', 'run', 30)]), ([], ['other']))

    def test_a_label_names_the_step_and_its_output(self):
        self.assertEqual(codegen_times.label(['tools/r1_preserve.py', '--gen', 'g', '--out', 'p/strict']), 'r1_preserve strict')
        self.assertEqual(codegen_times.label(['tools/codegen_batch8.py', '--gen', 'g', '--no-stamp']), 'codegen_batch8')


if __name__ == '__main__':
    unittest.main()
