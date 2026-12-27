"""Run with python tools/tests/game_folder_test.py. No disc images required."""
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'docker'))
import game_folder as game


def update_pair(parent):
    return [
        dict(name='default.xexp', parent=parent, dir=False, size=game.check_game_data.PATCH_SIZE),
        dict(name='update.rpf', parent=parent, dir=False, size=game.check_game_data.UPDATE_SIZE),
    ]


class GameFolderTest(unittest.TestCase):
    def test_install_disc_also_has_play_files(self):
        files = dict.fromkeys(['default.xex', 'common.rpf', 'xbox360a.rpf'])
        self.assertEqual(game.disc_kind(files), game.PLAY)
        files['content/545408A700000000'] = None
        self.assertEqual(game.disc_kind(files), game.INSTALL)

    def test_update_uses_play_pair_in_either_order(self):
        dirs = [dict(name='disc001', parent=-1, dir=True, index=4),
                dict(name='disc002', parent=-1, dir=True, index=9)]
        for first, last in [(4, 9), (9, 4)]:
            entries = dirs + update_pair(first) + update_pair(last)
            files = game.update_files(SimpleNamespace(entries=lambda: entries))
            self.assertEqual(files['default.xexp']['parent'], 9)
            self.assertEqual(files['update.rpf']['parent'], 9)

    def test_incomplete_play_pair_rejected(self):
        entries = [dict(name='disc002', parent=-1, dir=True, index=9)] + update_pair(4) + update_pair(9)[1:]
        with self.assertRaisesRegex(ValueError, 'default.xexp'):
            game.update_files(SimpleNamespace(entries=lambda: entries))

    def test_flat_update(self):
        files = game.update_files(SimpleNamespace(entries=lambda: update_pair(-1)))
        self.assertEqual(files['default.xexp']['parent'], -1)

    def test_resume_repairs_same_size_files_and_keeps_unchanged_ones(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in ['default.xex', 'default.xexp']:
                target = Path(tmp) / name
                target.write_bytes(b'disc1')
                game.save(target, 5, lambda part: part.write_bytes(b'disc2'))
                self.assertEqual(target.read_bytes(), b'disc2')
                before = target.stat()
                game.save(target, 5, lambda part: part.write_bytes(b'disc2'))
                self.assertEqual(target.stat().st_ino, before.st_ino)
                self.assertFalse((Path(tmp) / (name + '.part')).exists())
            archive = Path(tmp) / 'common.rpf'
            archive.write_bytes(b'large')
            game.save(archive, 5, lambda part: self.fail('unnecessary archive extraction'))


if __name__ == '__main__':
    unittest.main()
