# SPDX-License-Identifier: GPL-3.0-or-later
"""The frame rate limit at start (merge steps S2/S3; LittleBigPlanet 3 PC's 60 fps, src/runtime_lbp3_60fps.c).

lbppc.ini frame_rate_limit: 30 = the original game (LBPPC's default), 31..1000 a cap in presents per second, 0 = match
the display, -1 = unlimited. Anything but 30 installs their extra-frame hooks for this session (LBPPC_60FPS=<mode>),
paces the game on 60 Hz vblanks (as their port does: BB_VBLANK_HZ=60, no present-thread limit, the game's own flip rate)
instead of LBPPC's 480 Hz vblank with a 30 FPS limit, which would hold every second flip of a pass.

Online (BB_ONLINE=1) the limit is 30 until the two-PC co-op launch F2 passes (docs/merge/PLAN.md): the extra frames
are game-side work no peer has been checked against. LBPPC_60FPS_ONLINE=1 lifts that, for that launch only.
LBPPC_FRAME_RATE_LIMIT set by a tester is a session override (the in-game menu's later choice is still saved).
"""

from pathlib import Path

DEFAULT_MODE = '23'  # their default (lbp3_settings.h lbp3_60fps_mode: X, the full interpolation)


def normalize(limit: int) -> int:
    """As BbSettings::NormalizeFrameRateLimit: 30, 31..1000, 0 or -1."""
    if limit == 0:
        return 0
    if limit < 0:
        return -1
    return min(max(limit, 30), 1000)


def read_key(ini: Path, name: str, fallback: str) -> str:
    """One lbppc.ini value (the last line wins, as the game reads it)."""
    found = fallback
    try:
        for line in ini.read_text(encoding='utf-8', errors='replace').splitlines():
            key, sep, value = line.partition('=')
            if sep and key.strip() == name:
                found = value.strip()
    except OSError:
        pass
    return found


def read_limit(ini: Path) -> int:
    """frame_rate_limit from lbppc.ini; 30 when absent, unreadable or not a number."""
    try:
        return normalize(int(read_key(ini, 'frame_rate_limit', '30')))
    except ValueError:
        return 30


def apply(env: dict, ini: Path) -> str:
    """Sets the session's frame rate variables in env (before the 30 FPS defaults are set); returns a log line."""
    if env.get('LBPPC_FRAME_RATE_LIMIT'):
        try:
            limit = normalize(int(env['LBPPC_FRAME_RATE_LIMIT']))
        except ValueError:
            limit = 30
    else:
        limit = read_limit(ini)
    # run.py turns these into BB_ONLINE=1 later; any of them means an online session.
    online = env.get('BB_ONLINE') == '1' or bool(env.get('BB_SHADNET_NPID')) or bool(env.get('LBPPC_NP_USER'))
    if limit != 30 and online and env.get('LBPPC_60FPS_ONLINE') != '1':
        env['LBPPC_FRAME_RATE_LIMIT'] = '30'
        return f'Frame rate: limit {limit} kept at 30 online (60 fps waits for the co-op check)'
    if limit == 30 or env.get('LBPPC_60FPS') == '0':
        return ''
    # Frame generation wins (their rule: never both); the game keeps LBPPC's 30 FPS pacing for it.
    frame_gen = env.get('BB_FRAME_GEN') or read_key(ini, 'frame_gen', 'off')
    if frame_gen != 'off':
        env['LBPPC_FRAME_RATE_LIMIT'] = '30'
        return f'Frame rate: limit {limit} off while frame generation ({frame_gen}) is on'
    env['LBPPC_FRAME_RATE_LIMIT'] = str(limit)
    env.setdefault('LBPPC_60FPS', DEFAULT_MODE)
    env.setdefault('BB_VBLANK_HZ', '60')
    env.setdefault('BB_FPS_LIMIT', '0')
    return f'Frame rate: limit {limit}, extra frames on (mode {env["LBPPC_60FPS"]})'
