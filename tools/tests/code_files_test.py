import json
import os
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import code_files


class CodeFilesTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.gen, self.path = os.path.join(temp.name, 'generated'), os.path.join(temp.name, 'code_files.txt')
        self.sidecar = {'assignments': {'82000000': 1, '82000010': 0, '82000020': 1}, 'file_count': 3, 'max_file_bytes': 100, 'version': 2}
        code_files.write(self.sidecar, self.path)

    def put(self, sidecar):
        os.makedirs(self.gen, exist_ok=True)
        with open(os.path.join(self.gen, code_files.SIDECAR), 'w') as f:
            json.dump(sidecar, f)

    def test_a_tree_without_places_gets_those_of_the_list(self):
        self.assertTrue(code_files.restore(self.gen, self.path))
        self.assertEqual(code_files.load(self.gen), self.sidecar)
        self.assertFalse(code_files.restore(self.gen, self.path))

    def test_a_moved_function_goes_back(self):
        for changed in ({'assignments': dict(self.sidecar['assignments'], **{'82000000': 2})}, {'file_count': 2}):
            self.put({**self.sidecar, **changed})
            self.assertTrue(code_files.restore(self.gen, self.path))
            self.assertEqual(code_files.load(self.gen), self.sidecar)

    def test_a_new_function_keeps_the_place_the_generator_gave_it(self):
        self.put({**self.sidecar, 'assignments': dict(self.sidecar['assignments'], **{'82000030': 2})})
        self.assertFalse(code_files.restore(self.gen, self.path))


if __name__ == '__main__':
    unittest.main()
