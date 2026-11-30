# SPDX-License-Identifier: GPL-3.0-or-later
"""Players on this PC (#45): lbppc.ini local_players (the launcher's Controls page) -> LBPPC_LOCAL_PLAYERS for the game
(src/runtime_pad.c: 1..4, each further controller is another player). 1 when the line is absent (the default).

A LBPPC_LOCAL_PLAYERS a tester set (beta.env, the shell) wins over the file, as the other test switches do.
"""

from pathlib import Path

NAME = 'LBPPC_LOCAL_PLAYERS'
KEY = 'local_players'
MAX_PLAYERS = 4  # runtime_pad.c MAX_PLAYERS


def read_players(ini: Path) -> int:
    """lbppc.ini local_players (the last line wins, as the game reads the file), 1..4; 1 when absent or not a number."""
    found = '1'
    try:
        for line in ini.read_text(encoding='utf-8', errors='replace').splitlines():
            key, sep, value = line.partition('=')
            if sep and key.strip() == KEY:
                found = value.strip()
    except OSError:
        pass
    try:
        return min(max(int(found), 1), MAX_PLAYERS)
    except ValueError:
        return 1


def session(env: dict, ini: Path, base: dict = None) -> str:
    """Sets env's LBPPC_LOCAL_PLAYERS from lbppc.ini (none for one player) unless `base` (the environment before any
    session, default env itself) already has it; the log line, '' for one player."""
    base = env if base is None else base
    if base.get(NAME):
        env[NAME] = base[NAME]
        return f'Players on this PC: {base[NAME]} ({NAME})'
    players = read_players(ini)
    if players > 1:
        env[NAME] = str(players)
        return f'Players on this PC: {players}'
    env.pop(NAME, None)
    return ''
