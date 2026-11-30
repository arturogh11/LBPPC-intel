# SPDX-License-Identifier: GPL-3.0-or-later
"""The Upscaler choice (0.2.0, M-R13): lbppc.ini `upscaling` and `upscaling_quality` (the launcher's Game page and the
in-game menu) -> the game's environment for one session. Mirrors gpu/shim/lbppc_upscaling.h (tests/test_upscaling_env.py
checks the two agree).

- off, fsr1: as 0.1.x: the game renders at the launcher's Resolution (LBPPC_RENDER_RES), FSR 1 (BB_FSR1) or a plain
  stretch to the window.
- fsr3, fsr4, dlss: the Resolution is the output (window, display buffers, the game's UI: LBPPC_OUTPUT_RES); the scene
  renders at output / scale (LBPPC_RENDER_RES; Native AA renders at the output and only anti-aliases), and the GPU layer
  runs the upscaler through the LBP3 scene profile (LBPPC_UPSCALE_PROFILE, LBPPC_UPSCALING). Purely GPU-side: the game's
  steps are the same (online too).
- No `upscaling` line: nothing changes (the launcher's own FSR 1 setting, as before 0.2.0).

A LBPPC_UPSCALING a tester set (beta.env, the shell) wins over the file, as the other test switches do. The game writes
upscalers.ini beside lbppc.ini at each start (what this PC can run); the launcher greys the rest with its reason.
"""

import math
from pathlib import Path

KEY = 'upscaling'
QUALITY_KEY = 'upscaling_quality'
CHOICES = ('off', 'fsr1', 'fsr3', 'fsr4', 'dlss')  # lbppc_upscaling.h ChoiceKeys
NAMES = {'off': 'Off', 'fsr1': 'FSR 1', 'fsr3': 'FSR 3.1', 'fsr4': 'FSR 4', 'dlss': 'DLSS'}
TEMPORAL = ('fsr3', 'fsr4', 'dlss')
QUALITIES = ('native', 'quality', 'balanced', 'performance')  # lbppc_upscaling.h QualityKeys
QUALITY_NAMES = {'native': 'Native AA', 'quality': 'Quality', 'balanced': 'Balanced', 'performance': 'Performance'}
# lbppc_upscaling.h QualityScales (floats there: 1.7f is 1.7000000476837158, kept so both round alike)
SCALES = {'native': 1.0, 'quality': 1.5, 'balanced': 1.7000000476837158, 'performance': 2.0}
DEFAULT_QUALITY = 'quality'
SET = ('LBPPC_UPSCALING', 'LBPPC_UPSCALE_PROFILE', 'LBPPC_OUTPUT_RES', 'BB_UPSCALE_PRESET')
AVAILABILITY_FILE = 'upscalers.ini'


def read_ini(ini: Path) -> dict:
    """lbppc.ini as key -> value (the last line wins, as the game reads it); {} when missing."""
    values = {}
    try:
        for line in ini.read_text(encoding='utf-8', errors='replace').splitlines():
            key, sep, value = line.partition('=')
            if sep:
                values[key.strip()] = value.strip()
    except OSError:
        pass
    return values


def choice_of(values: dict):
    """(choice, quality) from lbppc.ini's values; choice None when the line is absent or unknown."""
    choice = values.get(KEY, '').lower()
    quality = values.get(QUALITY_KEY, '').lower()
    return (choice if choice in CHOICES else None), (quality if quality in QUALITIES else DEFAULT_QUALITY)


def parse_size(text: str):
    try:
        w, h = (int(v) for v in text.lower().split('x'))
        return (w, h) if w > 0 and h > 0 else None
    except (ValueError, AttributeError):
        return None


def render_size(output, quality: str):
    """lbppc_upscaling.h RenderSize: even sizes at output / scale, the output's aspect, at least 640x360."""
    scale = SCALES.get(quality, 1.0)

    def lround(x):
        return int(math.floor(x + 0.5))  # std::lround for positive values (Python's round() rounds halves to even)

    w, h = lround(output[0] / scale / 2.0) * 2, lround(output[1] / scale / 2.0) * 2
    if w < 640 or h < 360:
        grow = max(640.0 / max(1, w), 360.0 / max(1, h))
        w, h = lround(w * grow / 2.0) * 2, lround(h * grow / 2.0) * 2
    return min(w, output[0]), min(h, output[1])


def jitter_phases(render_width: int, output_width: int) -> int:
    """lbppc_upscaling.h JitterPhases: 8 x (output / render)^2, 8..256."""
    if not render_width or not output_width:
        return 8
    ratio = output_width / render_width
    return int(min(max(math.ceil(8.0 * ratio * ratio), 8.0), 256.0))


def availability(data_dir: Path) -> dict:
    """upscalers.ini (written by the game): choice -> None when it runs here, else the one-line reason. Missing file
    (the game never started here): {} (unknown, nothing greyed but DLSS without its files, the launcher's own check)."""
    found = {}
    for key, value in read_ini(Path(data_dir) / AVAILABILITY_FILE).items():
        if key in TEMPORAL:
            found[key] = None if value == 'ok' else value
    return found


def session(env: dict, ini: Path, base: dict = None) -> str:
    """Sets the session's upscaler environment from lbppc.ini (see the module text); `base` is the environment before
    any session (default env itself: a restart from the menu starts from it again). Returns the log line."""
    base = env if base is None else base
    for name in SET:
        if name in base:
            env[name] = base[name]
        else:
            env.pop(name, None)
    if 'LBPPC_RENDER_RES' in base:
        env['LBPPC_RENDER_RES'] = base['LBPPC_RENDER_RES']
    values = read_ini(ini)
    choice, quality = choice_of(values)
    tester = base.get('LBPPC_UPSCALING', '').lower()
    if tester in CHOICES:
        choice = tester
        quality = base.get('LBPPC_UPSCALE_QUALITY', quality).lower()
        quality = quality if quality in QUALITIES else DEFAULT_QUALITY
    if choice is None:
        return ''
    if choice not in TEMPORAL:
        env.pop('LBPPC_UPSCALING', None)
        env['BB_FSR1'] = '1' if choice == 'fsr1' else '0'
        return f'Upscaler: {NAMES[choice]}'
    output = parse_size(base.get('LBPPC_RENDER_RES', '')) or (1920, 1080)
    render = render_size(output, quality)
    env['LBPPC_UPSCALING'] = choice
    env['LBPPC_UPSCALE_PROFILE'] = 'lbp3'
    env['BB_UPSCALE_PRESET'] = str(QUALITIES.index(quality))
    env['BB_FSR1'] = '0'
    env['LBPPC_RENDER_RES'] = f'{render[0]}x{render[1]}'
    if render != output:
        env['LBPPC_OUTPUT_RES'] = f'{output[0]}x{output[1]}'
    else:
        env.pop('LBPPC_OUTPUT_RES', None)
    return (f'Upscaler: {NAMES[choice]} {QUALITY_NAMES[quality]}: scene {render[0]}x{render[1]}, '
            f'output {output[0]}x{output[1]}')
