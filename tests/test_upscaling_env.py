# SPDX-License-Identifier: GPL-3.0-or-later
"""scripts/upscaling_env.py (0.2.0, M-R13): lbppc.ini upscaling / upscaling_quality -> the session's environment, the
same tables as gpu/shim/lbppc_upscaling.h, render sizes, jitter cycle, upscalers.ini. Synthetic data only."""
import re
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import upscaling_env as up  # noqa: E402

HEADER = (ROOT / 'gpu' / 'shim' / 'lbppc_upscaling.h').read_text(encoding='utf-8')


def header_strings(name):
    body = re.search(name + r'\{([^}]*)\}', HEADER).group(1)
    return tuple(re.findall(r'"([^"]*)"', body))


class TablesTest(unittest.TestCase):
    def test_same_keys_names_and_scales_as_the_header(self):
        self.assertEqual(header_strings('ChoiceKeys'), up.CHOICES)
        self.assertEqual(header_strings('ChoiceNames'), tuple(up.NAMES[c] for c in up.CHOICES))
        self.assertEqual(header_strings('QualityKeys'), up.QUALITIES)
        self.assertEqual(header_strings('QualityNames'), tuple(up.QUALITY_NAMES[q] for q in up.QUALITIES))
        scales = re.search(r'QualityScales\{([^}]*)\}', HEADER).group(1)
        values = [float(v.strip().rstrip('f')) for v in scales.split(',')]
        self.assertEqual(values, [round(up.SCALES[q], 6) for q in up.QUALITIES])

    def test_render_sizes_as_the_cpp_test(self):
        # tests/test_lbp_upscaling.cpp's table: both sides round alike.
        cases = {((3840, 2160), 'native'): (3840, 2160), ((3840, 2160), 'quality'): (2560, 1440),
                 ((3840, 2160), 'balanced'): (2258, 1270), ((3840, 2160), 'performance'): (1920, 1080),
                 ((2560, 1440), 'quality'): (1706, 960), ((1920, 1080), 'quality'): (1280, 720),
                 ((1920, 1080), 'performance'): (960, 540), ((1280, 720), 'performance'): (640, 360),
                 ((1024, 576), 'performance'): (640, 360), ((3440, 1440), 'balanced'): (2024, 848)}
        for (output, quality), want in cases.items():
            self.assertEqual(up.render_size(output, quality), want, (output, quality))

    def test_jitter_cycle(self):
        self.assertEqual(up.jitter_phases(1920, 1920), 8)
        self.assertEqual(up.jitter_phases(1280, 1920), 18)
        self.assertEqual(up.jitter_phases(960, 1920), 32)
        self.assertEqual(up.jitter_phases(100, 3840), 256)
        self.assertEqual(up.jitter_phases(0, 1920), 8)


class SessionTest(unittest.TestCase):
    def folder(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        return Path(folder.name)

    def ini(self, text):
        path = self.folder() / 'lbppc.ini'
        path.write_text(text, encoding='utf-8')
        return path

    def test_no_line_changes_nothing(self):
        env = {'LBPPC_RENDER_RES': '2560x1440', 'BB_FSR1': '1'}
        self.assertEqual(up.session(env, self.ini('upscaler=fsr3\nframe_gen=dlss\n')), '')
        self.assertEqual(env, {'LBPPC_RENDER_RES': '2560x1440', 'BB_FSR1': '1'})
        self.assertEqual(up.session(env, Path('missing-dir/lbppc.ini')), '')

    def test_fsr1_and_off(self):
        env = {'LBPPC_RENDER_RES': '1280x720', 'BB_FSR1': '0'}
        self.assertEqual(up.session(env, self.ini('upscaling=fsr1\n')), 'Upscaler: FSR 1')
        self.assertEqual(env, {'LBPPC_RENDER_RES': '1280x720', 'BB_FSR1': '1'})
        self.assertEqual(up.session(env, self.ini('upscaling=off\n')), 'Upscaler: Off')
        self.assertEqual(env['BB_FSR1'], '0')
        self.assertNotIn('LBPPC_UPSCALING', env)

    def test_temporal_quality(self):
        env = {'LBPPC_RENDER_RES': '3840x2160'}
        line = up.session(env, self.ini('upscaling=dlss\nupscaling_quality=quality\n'))
        self.assertEqual(line, 'Upscaler: DLSS Quality: scene 2560x1440, output 3840x2160')
        self.assertEqual(env['LBPPC_RENDER_RES'], '2560x1440')
        self.assertEqual(env['LBPPC_OUTPUT_RES'], '3840x2160')
        self.assertEqual(env['LBPPC_UPSCALING'], 'dlss')
        self.assertEqual(env['LBPPC_UPSCALE_PROFILE'], 'lbp3')
        self.assertEqual(env['BB_UPSCALE_PRESET'], '1')
        self.assertEqual(env['BB_FSR1'], '0')

    def test_native_aa_has_no_output_size(self):
        env = {'LBPPC_RENDER_RES': '1920x1080'}
        up.session(env, self.ini('upscaling=fsr3\nupscaling_quality=native\n'))
        self.assertEqual(env['LBPPC_RENDER_RES'], '1920x1080')
        self.assertNotIn('LBPPC_OUTPUT_RES', env)
        self.assertEqual(env['BB_UPSCALE_PRESET'], '0')

    def test_default_quality_and_default_resolution(self):
        env = {}
        up.session(env, self.ini('upscaling=fsr4\nupscaling_quality=nonsense\n'))
        self.assertEqual((env['LBPPC_RENDER_RES'], env['LBPPC_OUTPUT_RES']), ('1280x720', '1920x1080'))

    def test_restart_starts_from_the_base(self):
        # A restart from the menu: the base (before any session) again, then the file's new choice.
        base = {'LBPPC_RENDER_RES': '2560x1440'}
        env = dict(base)
        up.session(env, self.ini('upscaling=fsr3\nupscaling_quality=performance\n'), base=base)
        self.assertEqual(env['LBPPC_RENDER_RES'], '1280x720')
        up.session(env, self.ini('upscaling=off\n'), base=base)
        self.assertEqual(env['LBPPC_RENDER_RES'], '2560x1440')
        for name in ('LBPPC_OUTPUT_RES', 'LBPPC_UPSCALING', 'LBPPC_UPSCALE_PROFILE', 'BB_UPSCALE_PRESET'):
            self.assertNotIn(name, env)

    def test_tester_switch_wins(self):
        base = {'LBPPC_RENDER_RES': '1920x1080', 'LBPPC_UPSCALING': 'fsr3', 'LBPPC_UPSCALE_QUALITY': 'balanced'}
        env = dict(base)
        up.session(env, self.ini('upscaling=dlss\n'), base=base)
        self.assertEqual(env['LBPPC_UPSCALING'], 'fsr3')
        self.assertEqual(env['LBPPC_RENDER_RES'], '1130x636')

    def test_availability_file(self):
        folder = self.folder()
        self.assertEqual(up.availability(folder), {})
        (folder / up.AVAILABILITY_FILE).write_text(
            '# written by the game\nfsr3=ok\nfsr4=needs an AMD Radeon RX 9000 GPU\ndlss=needs an NVIDIA RTX GPU\n',
            encoding='utf-8')
        self.assertEqual(up.availability(folder), {'fsr3': None, 'fsr4': 'needs an AMD Radeon RX 9000 GPU',
                                                   'dlss': 'needs an NVIDIA RTX GPU'})


if __name__ == '__main__':
    unittest.main()
