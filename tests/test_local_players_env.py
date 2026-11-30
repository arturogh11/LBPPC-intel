# SPDX-License-Identifier: GPL-3.0-or-later
"""scripts/local_players_env.py: Players on this PC (#45), lbppc.ini local_players -> LBPPC_LOCAL_PLAYERS."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import local_players_env as lp  # noqa: E402


class LocalPlayersEnvTest(unittest.TestCase):
    def ini(self, text):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        path = Path(folder.name) / 'lbppc.ini'
        path.write_text(text, encoding='utf-8')
        return path

    def test_default_is_one_player(self):
        env = {}
        self.assertEqual(lp.session(env, self.ini('frame_rate_limit=60\n')), '')
        self.assertNotIn(lp.NAME, env)
        self.assertEqual(lp.session(env, Path('missing.ini')), '')
        self.assertNotIn(lp.NAME, env)

    def test_two_players(self):
        env = {}
        self.assertEqual(lp.session(env, self.ini('local_players=2\n')), 'Players on this PC: 2')
        self.assertEqual(env[lp.NAME], '2')

    def test_range_and_last_line(self):
        self.assertEqual(lp.read_players(self.ini('local_players=9\n')), 4)
        self.assertEqual(lp.read_players(self.ini('local_players=0\n')), 1)
        self.assertEqual(lp.read_players(self.ini('local_players=x\n')), 1)
        self.assertEqual(lp.read_players(self.ini('local_players=3\nlocal_players=2\n')), 2)

    def test_back_to_one_at_a_restart(self):
        env = {}
        lp.session(env, self.ini('local_players=3\n'), base={})
        self.assertEqual(env[lp.NAME], '3')
        lp.session(env, self.ini('local_players=1\n'), base={})
        self.assertNotIn(lp.NAME, env)

    def test_tester_switch_wins(self):
        base = {lp.NAME: '4'}
        env = dict(base)
        self.assertIn('4', lp.session(env, self.ini('local_players=2\n'), base=base))
        self.assertEqual(env[lp.NAME], '4')


if __name__ == '__main__':
    unittest.main()
