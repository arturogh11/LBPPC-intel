# SPDX-License-Identifier: GPL-2.0-or-later
"""The launcher and the in-game menu share lbppc.ini's frame_gen and frame_rate_limit (design C1,
docs/merge/SETTINGS-OVERLAY-DESIGN.md step 1): the launcher's save no longer puts back the values it read at its start;
60 is the default frame rate and a 30 the merge betas wrote by default is dropped once. Synthetic files in a temporary
folder; no launcher window."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'scripts'), str(ROOT / 'launcher')]
try:
    import lbppc_launcher as L
except ImportError as error:  # CI's Python without Pillow or Tk
    L, SKIP = None, f'launcher not importable: {error}'
else:
    SKIP = None


@unittest.skipIf(L is None, SKIP)
class IniSyncTest(unittest.TestCase):
    NAMES = ('DATA', 'USER', 'SETTINGS', 'INI')

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        folder = Path(self.temp.name)
        self.saved = {name: getattr(L, name) for name in self.NAMES}
        L.DATA, L.USER, L.INI = folder, folder / 'user', folder / 'lbppc.ini'
        L.SETTINGS = L.USER / 'launcher.json'
        L.USER.mkdir()

    def tearDown(self):
        for name, value in self.saved.items():
            setattr(L, name, value)
        L._INI_SYNCED.clear()
        self.temp.cleanup()

    def launcher_json(self, **values):
        L.SETTINGS.write_text(json.dumps({'frame_rate_default': '60', **values}), encoding='utf-8')

    def ini(self):
        return dict(line.split('=', 1) for line in L.INI.read_text(encoding='utf-8').splitlines() if '=' in line)

    def game_sets(self, **values):
        """What the in-game menu's Save does: the lines replaced, the others kept."""
        lines = [line for line in L.INI.read_text(encoding='utf-8').splitlines()
                 if line.split('=', 1)[0] not in values]
        L.INI.write_text('\n'.join(lines + [f'{k}={v}' for k, v in values.items()]) + '\n', encoding='utf-8')

    def test_in_game_change_is_kept(self):
        self.launcher_json(frame_gen='off')
        L.INI.write_text('show_fps=1\nframe_gen=off\nframe_rate_limit=30\n', encoding='utf-8')
        settings = L.load_settings()
        self.assertEqual((settings['frame_gen'], settings['frame_rate']), ('off', '30'))
        self.game_sets(frame_gen='fsr3', frame_rate_limit='120')
        L.save_settings(settings)  # finished() -> refresh_game() -> store() before the fix put off / 30 back
        self.assertEqual((self.ini()['frame_gen'], self.ini()['frame_rate_limit']), ('fsr3', '120'))
        self.assertEqual(self.ini()['show_fps'], '1')
        L.read_ini_choices(settings)  # finished() re-reads the file
        self.assertEqual((settings['frame_gen'], settings['frame_rate']), ('fsr3', '120'))
        L.save_settings(settings)
        self.assertEqual((self.ini()['frame_gen'], self.ini()['frame_rate_limit']), ('fsr3', '120'))

    def test_launcher_change_is_written(self):
        self.launcher_json()
        L.INI.write_text('frame_gen=off\nframe_rate_limit=30\n', encoding='utf-8')
        settings = L.load_settings()
        settings.update(frame_gen='dlss', frame_rate='120')
        L.save_settings(settings)
        self.assertEqual((self.ini()['frame_gen'], self.ini()['frame_rate_limit']), ('dlss', '120'))
        settings['frame_rate'] = '30'
        L.save_settings(settings)
        self.assertEqual(self.ini()['frame_rate_limit'], '30')

    def test_latest_wins(self):
        self.launcher_json()
        L.INI.write_text('frame_gen=off\nframe_rate_limit=60\n', encoding='utf-8')
        settings = L.load_settings()
        # The game first, then the launcher: the launcher's.
        self.game_sets(frame_rate_limit='120', frame_gen='fsr3')
        settings['frame_rate'] = '30'
        L.save_settings(settings)
        self.assertEqual((self.ini()['frame_rate_limit'], self.ini()['frame_gen']), ('30', 'fsr3'))
        # The launcher first (while the game runs), then the game: the game's.
        settings['frame_gen'] = 'dlss'
        L.save_settings(settings)
        self.assertEqual(self.ini()['frame_gen'], 'dlss')
        self.game_sets(frame_gen='off', frame_rate_limit='0')
        L.save_settings(settings)
        self.assertEqual((self.ini()['frame_gen'], self.ini()['frame_rate_limit']), ('off', '0'))

    def test_custom_limit_kept(self):
        self.launcher_json()
        L.INI.write_text('frame_rate_limit=144\n', encoding='utf-8')
        settings = L.load_settings()
        self.assertEqual(settings['frame_rate'], L.FRAME_RATE_CUSTOM)
        L.save_settings(settings)
        self.assertEqual(self.ini()['frame_rate_limit'], '144')

    def test_default_60_not_written(self):
        settings = L.load_settings()  # a new install: no files
        self.assertEqual(settings['frame_rate'], '60')
        L.save_settings(settings)
        self.assertNotIn('frame_rate_limit', self.ini())
        self.assertIn('frame_gen', self.ini())
        self.assertEqual(json.loads(L.SETTINGS.read_text())['frame_rate_default'], '60')

    def test_written_by_default_30_is_dropped_once(self):
        # 0.1.7-beta1 / 0.2.0-beta1 wrote frame_rate_limit=30 on every save; their launcher.json has no marker.
        L.SETTINGS.write_text(json.dumps({'frame_gen': 'dlss', 'frame_rate': '30'}), encoding='utf-8')
        L.INI.write_text('frame_gen=dlss\nframe_rate_limit=30\nshow_fps=1\n', encoding='utf-8')
        settings = L.load_settings()
        self.assertEqual(settings['frame_rate'], '60')
        self.assertNotIn('frame_rate_limit', self.ini())
        self.assertEqual(self.ini()['show_fps'], '1')
        L.save_settings(settings)
        self.assertNotIn('frame_rate_limit', self.ini())
        # Chosen again after that: 30 stays 30.
        settings['frame_rate'] = '30'
        L.save_settings(settings)
        self.assertEqual(L.load_settings()['frame_rate'], '30')
        self.assertEqual(self.ini()['frame_rate_limit'], '30')

    def test_explicit_30_with_marker_stays(self):
        self.launcher_json()
        L.INI.write_text('frame_rate_limit=30\n', encoding='utf-8')
        self.assertEqual(L.load_settings()['frame_rate'], '30')
        self.assertEqual(self.ini()['frame_rate_limit'], '30')

    def test_other_limits_survive_the_migration(self):
        L.SETTINGS.write_text(json.dumps({'frame_rate': '120'}), encoding='utf-8')
        L.INI.write_text('frame_rate_limit=120\n', encoding='utf-8')
        self.assertEqual(L.load_settings()['frame_rate'], '120')
        self.assertEqual(self.ini()['frame_rate_limit'], '120')


if __name__ == '__main__':
    unittest.main()
