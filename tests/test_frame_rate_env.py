# SPDX-License-Identifier: GPL-3.0-or-later
"""scripts/frame_rate_env.py: the frame rate limit at start (merge S2/S3)."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import frame_rate_env  # noqa: E402


class FrameRateEnvTest(unittest.TestCase):
    def ini(self, text):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        path = Path(folder.name) / 'lbppc.ini'
        path.write_text(text, encoding='utf-8')
        return path

    def test_default_is_the_original_game(self):
        env = {}
        self.assertEqual(frame_rate_env.apply(env, self.ini('upscaler=fsr3\n')), '')
        self.assertEqual(env, {})
        self.assertEqual(frame_rate_env.apply(env, Path('missing.ini')), '')
        self.assertEqual(env, {})

    def test_limit_above_30_installs_the_extra_frames(self):
        env = {}
        line = frame_rate_env.apply(env, self.ini('frame_rate_limit=60\n'))
        self.assertIn('extra frames on', line)
        self.assertEqual(env['LBPPC_FRAME_RATE_LIMIT'], '60')
        self.assertEqual(env['LBPPC_60FPS'], frame_rate_env.DEFAULT_MODE)
        self.assertEqual(env['BB_VBLANK_HZ'], '60')
        self.assertEqual(env['BB_FPS_LIMIT'], '0')

    def test_values_are_normalized(self):
        self.assertEqual(frame_rate_env.read_limit(self.ini('frame_rate_limit=12\n')), 30)
        self.assertEqual(frame_rate_env.read_limit(self.ini('frame_rate_limit=5000\n')), 1000)
        self.assertEqual(frame_rate_env.read_limit(self.ini('frame_rate_limit=-7\n')), -1)
        self.assertEqual(frame_rate_env.read_limit(self.ini('frame_rate_limit=0\n')), 0)
        self.assertEqual(frame_rate_env.read_limit(self.ini('frame_rate_limit=x\n')), 30)
        self.assertEqual(frame_rate_env.read_limit(self.ini('frame_rate_limit=60\nframe_rate_limit=120\n')), 120)

    def test_online_stays_at_30(self):
        for online in ({'BB_ONLINE': '1'}, {'BB_SHADNET_NPID': 'player'}, {'LBPPC_NP_USER': 'player'}):
            env = dict(online)
            line = frame_rate_env.apply(env, self.ini('frame_rate_limit=144\n'))
            self.assertIn('online', line)
            self.assertEqual(env['LBPPC_FRAME_RATE_LIMIT'], '30')
            self.assertNotIn('LBPPC_60FPS', env)
            self.assertNotIn('BB_VBLANK_HZ', env)

    def test_online_check_switch(self):
        env = {'BB_ONLINE': '1', 'LBPPC_60FPS_ONLINE': '1'}
        frame_rate_env.apply(env, self.ini('frame_rate_limit=60\n'))
        self.assertEqual(env['LBPPC_60FPS'], frame_rate_env.DEFAULT_MODE)

    def test_session_override_and_tester_choices_win(self):
        env = {'LBPPC_FRAME_RATE_LIMIT': '120', 'LBPPC_60FPS': '3', 'BB_VBLANK_HZ': '0'}
        frame_rate_env.apply(env, self.ini('frame_rate_limit=30\n'))
        self.assertEqual(env['LBPPC_FRAME_RATE_LIMIT'], '120')
        self.assertEqual(env['LBPPC_60FPS'], '3')
        self.assertEqual(env['BB_VBLANK_HZ'], '0')
        env = {'LBPPC_60FPS': '0'}
        self.assertEqual(frame_rate_env.apply(env, self.ini('frame_rate_limit=60\n')), '')
        self.assertNotIn('BB_VBLANK_HZ', env)


if __name__ == '__main__':
    unittest.main()
