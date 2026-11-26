"""scripts/lbp3_ini_import.py: LittleBigPlanet 3 PC's lbp3.ini into lbppc.ini, once, never overwriting."""
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'scripts'))
import lbp3_ini_import as imp  # noqa: E402


class Lbp3IniImportTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.dir = Path(self.temp.name)
        self.theirs = self.dir / 'lbp3.ini'
        self.ours = self.dir / 'lbppc.ini'

    def tearDown(self):
        self.temp.cleanup()

    def test_adds_missing_keeps_ours_once(self):
        self.theirs.write_text('# lbp3\nupscaler=fsr4\nfps_limit=60\nframe_generation=fsr3\npad_map=cross:circle\n'
                               'overlay_fps=1\n', encoding='utf-8')
        self.ours.write_text('upscaler=dlss\nsharp_ui=1', encoding='utf-8')
        added = imp.import_ini(self.theirs, self.ours)
        self.assertEqual(added, ['fps_limit', 'frame_gen', 'overlay_fps'])
        values = imp.read_ini(self.ours)
        self.assertEqual(values['upscaler'], 'dlss')  # ours kept
        self.assertEqual(values['frame_gen'], 'fsr3')  # their name renamed
        self.assertNotIn('pad_map', values)  # input.ini, later
        self.assertEqual(values['sharp_ui'], '1')
        self.assertEqual(values[imp.DONE_KEY], '1')
        self.theirs.write_text('vsync=0\n', encoding='utf-8')
        self.assertEqual(imp.import_ini(self.theirs, self.ours), [])  # once
        self.assertNotIn('vsync', imp.read_ini(self.ours))

    def test_unknown_values_and_no_files(self):
        self.theirs.write_text('upscaler=xess\nframe_generation=off\n', encoding='utf-8')
        self.assertEqual(imp.import_ini(self.theirs, self.ours), ['frame_gen'])  # lbppc.ini made
        self.assertNotIn('upscaler', imp.read_ini(self.ours))
        self.assertEqual(imp.import_ini(self.dir / 'missing.ini', self.dir / 'other.ini'), [])
        self.assertFalse((self.dir / 'other.ini').exists())


if __name__ == '__main__':
    unittest.main()
