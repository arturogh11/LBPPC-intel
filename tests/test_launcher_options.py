# SPDX-License-Identifier: GPL-3.0-or-later
"""launcher/launcher_options.py (merge M-R11): every lbppc.ini key the in-game menu has a row for has a launcher
control or is on the in-game-only list with a reason; launcher names are the menu's own."""
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'launcher'))
import launcher_options as LO  # noqa: E402

SETTINGS = (ROOT / 'gpu' / 'shim' / 'bbport_settings.cpp').read_text(encoding='utf-8')
# M-R13: the menu's rows take their labels from its row table (bbport_menu_rows.cpp).
OVERLAY = (ROOT / 'gpu' / 'shim' / 'bbport_overlay.cpp').read_text(encoding='utf-8') + \
    (ROOT / 'gpu' / 'shim' / 'bbport_menu_rows.cpp').read_text(encoding='utf-8')
# The menu's keys outside the three tables (Save's own lines) that came with the merge.
OTHER_MERGED = {'gyro_sensitivity', 'mouse_create_speed', 'menu_tab', 'player1_pad', 'player2_pad', 'player3_pad',
                'player4_pad', 'frame_rate_limit', 'bloom', 'async_shaders', 'dlss_model', 'mute_unfocused'}


def table(name):
    body = re.search(r'constexpr \w+ ' + name + r'\[\] = \{(.*?)\n\};', SETTINGS, re.S)
    return set(re.findall(r'\{"(\w+)"', body.group(1)))


class LauncherOptionsTest(unittest.TestCase):
    def test_every_menu_key_has_a_place(self):
        keys = table('Readouts') | table('Switches') | table('IntKeys') | OTHER_MERGED
        self.assertGreater(len(keys), 30)
        placed = LO.launcher_keys() | set(LO.IN_GAME_ONLY)
        self.assertEqual(sorted(keys - placed), [], 'menu keys with no launcher control and no in-game-only reason')
        self.assertEqual(sorted(set(LO.IN_GAME_ONLY) & LO.launcher_keys()), [])

    def test_names_are_the_menus(self):
        named = LO.COUNTER_MAIN + LO.COUNTER_MORE + LO.RECORDING + LO.REPORTS + LO.GAME_EXTRAS + LO.CONTROLS
        for key, name, _on in named:
            self.assertIn(f'"{name}"', OVERLAY, f'{key}: "{name}" is not a menu name')
        for name in LO.MENU_LOOKS:
            self.assertIn(f'"{name}"', OVERLAY)
        for key, name, _on, _hint in LO.DEBUG:
            self.assertIn(f'"{name}"', OVERLAY)

    def test_menu_looks(self):
        # M-R13: three looks, by menu_style value; a kept look 1 / 2 listed while chosen; look 0 never moved shows LBPPC.
        self.assertEqual(LO.menu_looks({}), (LO.MENU_LOOKS, [4, 3, 0], 0))
        self.assertEqual(LO.menu_looks({'menu_style': '0'})[2], 0)
        self.assertEqual(LO.menu_looks({'menu_style': '0', 'menu_style_seen': '4'})[2], 2)
        self.assertEqual(LO.menu_looks({'menu_style': '3'})[2], 1)
        names, styles, index = LO.menu_looks({'menu_style': '2', 'menu_style_seen': '4'})
        self.assertEqual((names[index], styles[index]), ('LittleBigPlanet 3 PC (craft)', 2))
        self.assertEqual(LO.menu_looks({'menu_style': 'x'})[2], 0)
        self.assertIn('"LittleBigPlanet 3 PC (dark)"', OVERLAY)

    def test_game_page_names_are_the_menus(self):
        # The Game page's Settings lists with a menu row of the same thing (OPTIONS in lbppc_launcher.py; its
        # resolution, low latency, FSR 1 upscaling and language are the launcher's own start settings).
        launcher = (ROOT / 'launcher' / 'lbppc_launcher.py').read_text(encoding='utf-8')
        options = dict(re.findall(r"^\s*(?:OPTIONS = \[)?\('(\w+)', N_\('([^']+)'\)", launcher, re.M))
        menu = (ROOT / 'gpu' / 'shim' / 'lbp3_menu_options.h').read_text(encoding='utf-8')
        self.assertIn('FrameRateName = "Frame rate";', menu)
        self.assertEqual(options['frame_rate'], 'Frame rate')
        for key, name in (('frame_gen', 'Frame generation'), ('display', 'Display mode')):
            self.assertEqual(options[key], name)
            self.assertIn(f'"{name}"', OVERLAY)

    def test_slow_pc_settings(self):
        # 0.2.0: the Slow PC settings link changes only what differs, and each value is one of its list's values.
        launcher = (ROOT / 'launcher' / 'lbppc_launcher.py').read_text(encoding='utf-8')
        self.assertEqual(dict(LO.SLOW_PC), {'resolution': '1280x720', 'upscaling': 'fsr1', 'frame_rate': '30',
                                            'frame_gen': 'off'})
        for key, value in LO.SLOW_PC:
            self.assertIn(f"'{value}'", launcher, key)
        defaults = {'resolution': '1920x1080', 'upscaling': 'off', 'frame_rate': '60', 'frame_gen': 'dlss'}
        self.assertEqual(LO.slow_pc_changes(defaults), [('resolution', '1920x1080', '1280x720'),
                                                        ('upscaling', 'off', 'fsr1'), ('frame_rate', '60', '30'),
                                                        ('frame_gen', 'dlss', 'off')])
        self.assertEqual(LO.slow_pc_changes(dict(LO.SLOW_PC)), [])
        self.assertEqual(LO.slow_pc_changes({**dict(LO.SLOW_PC), 'frame_rate': '120'}), [('frame_rate', '120', '30')])
        # The launcher's defaults are not the slow PC ones (Ethan decides defaults; this is a choice).
        self.assertIn("'resolution': '1920x1080'", launcher)
        self.assertIn("FRAME_RATE_DEFAULT = '60'", launcher)

    def test_integrated_gpu(self):
        # scripts/vulkan_check.py's answer: the card the game uses.
        card = {'ok': True, 'device': {'name': 'AMD Radeon(TM) Graphics', 'type': 'integrated', 'missing': []}}
        self.assertEqual(LO.integrated_gpu(card), 'AMD Radeon(TM) Graphics')
        self.assertEqual(LO.integrated_gpu({'device': {'name': 'NVIDIA GeForce RTX 4090', 'type': 'discrete'}}), '')
        self.assertEqual(LO.integrated_gpu({'device': {'name': 'llvmpipe', 'type': 'cpu'}}), '')
        for unknown in (None, {}, {'problem': 'loader', 'device': None}, [], 'x'):
            self.assertIsNone(LO.integrated_gpu(unknown))

    def test_defaults_are_the_games(self):
        header = (ROOT / 'gpu' / 'shim' / 'bbport_settings.h').read_text(encoding='utf-8')
        members = dict(re.findall(r'\{"(\w+)", &Values::(\w+)\}', SETTINGS))
        for key, _name, on in LO.COUNTER_MAIN + LO.COUNTER_MORE + LO.RECORDING + LO.REPORTS + LO.GAME_EXTRAS + \
                LO.CONTROLS + [(k, n, o) for k, n, o, _h in LO.DEBUG]:
            member = members.get(key, key)  # mute_unfocused: Save's own line, the member's name
            default = re.search(r'std::atomic<bool> (?:\w+\{\w+\}, )*' + member + r'\{(\w+)\}', header)
            self.assertIsNotNone(default, key)
            self.assertEqual(default.group(1) == 'true', on, key)


if __name__ == '__main__':
    unittest.main()
