"""Settings of LittleBigPlanet 3 PC (sethlikepie, Emre_exe; its lbp3.ini) into LBPPC's lbppc.ini, once (merge step G2,
docs/merge/PLAN.md section 4).

Every key of lbp3.ini that lbppc.ini does not have yet is added under its own name (their features read them as they
arrive; the game keeps keys it does not know when it saves, bbport_settings.cpp). A key lbppc.ini already has is never
overwritten. Different names for one thing: their frame_generation is our frame_gen. Not imported: pad_map / key_map
(their button mapping, which LBPPC keeps in input.ini: converted later, with their Controllers page), and an upscaler or
frame generation value LBPPC does not have (xess, fsr1: LBPPC's default stays). lbp3.ini itself is left in place;
lbppc.ini gets lbp3_ini_imported=1, so it happens once.

usage: python scripts/lbp3_ini_import.py <lbp3.ini> <lbppc.ini>
"""
from pathlib import Path
import sys

DONE_KEY = 'lbp3_ini_imported'
RENAMED = {'frame_generation': 'frame_gen'}
# pad_map / key_map: the Controllers page and input.ini. online_id: accounts are LBPPC's (PLAN section 4, never their
# fixed-code sign-in). lbp3_60fps / lbp3_60fps_rate: their old 60 fps keys (frame_rate_limit is the one setting).
SKIPPED = {'pad_map', 'key_map', 'online_id', 'lbp3_60fps', 'lbp3_60fps_rate'}
VALUES = {  # LBPPC's names (bbport_settings.cpp UpscalerName / FrameGenName)
    'upscaler': {'off', 'fsr3', 'fsr4', 'fsr411', 'taa', 'dlss', 'fsr412'},
    'frame_gen': {'off', 'fsr3', 'dlss', 'fsr401', 'fsr402'},
}


def read_ini(path):
    """key -> value of an ini file (empty when it does not exist); comments and other lines skipped."""
    try:
        lines = Path(path).read_text(encoding='utf-8', errors='replace').splitlines()
    except OSError:
        return {}
    values = {}
    for line in lines:
        if '=' in line and not line.lstrip().startswith(('#', ';', '[')):
            key, value = line.split('=', 1)
            values.setdefault(key.strip(), value.strip())
    return values


def import_ini(lbp3_ini, lbppc_ini):
    """Adds lbp3.ini's keys lbppc.ini lacks. Returns the keys added (empty when done before or nothing to add)."""
    lbppc_ini = Path(lbppc_ini)
    ours = read_ini(lbppc_ini)
    if ours.get(DONE_KEY) == '1' or not Path(lbp3_ini).is_file():
        return []
    added = []
    for key, value in read_ini(lbp3_ini).items():
        key = RENAMED.get(key, key)
        if key in SKIPPED or key in ours or key == DONE_KEY or not key.replace('_', '').isalnum():
            continue
        if key in VALUES and value not in VALUES[key]:
            continue
        ours[key] = value
        added.append(key)
    text = lbppc_ini.read_text(encoding='utf-8') if lbppc_ini.is_file() else ''
    if text and not text.endswith('\n'):
        text += '\n'
    text += ''.join(f'{key}={ours[key]}\n' for key in added) + f'{DONE_KEY}=1\n'
    lbppc_ini.write_text(text, encoding='utf-8')
    return added


if __name__ == '__main__':
    if len(sys.argv) != 3:
        sys.exit(__doc__.strip().splitlines()[-1])
    keys = import_ini(sys.argv[1], sys.argv[2])
    print(f'{len(keys)} settings imported from {sys.argv[1]}' + (f': {", ".join(keys)}' if keys else ''))
