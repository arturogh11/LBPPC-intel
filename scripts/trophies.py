#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Trophy list for the runtime (src/runtime_services.c): unpacks sce_sys/trophy/trophy00.trp.

A copy of the console's installed set (--console-dir, newer and with the DLC trophies) wins over
the game's. Writes <out>/trophy/: the trophy pictures (TROPnnn.PNG, ICON0.PNG, never encrypted) and
trophies.txt, the list the runtime reads (names, grades, platinum parent). The names live in
TROP.ESFM, encrypted with the console's trophy key, which the user supplies like in shadPS4:
LBP3_TROPHY_KEY=<32 hex digits>, or "ReleaseTrophyKey" in a shadPS4 keys.json (--keys). Without
the key trophies still unlock and show their picture, but have no names or grades.

trophies.txt (UTF-8, tab-separated; without the key only the title line, names empty):
  title <TAB> np_comm_id <TAB> game name <TAB> game description
  id <TAB> grade (P/G/S/B) <TAB> hidden (0/1) <TAB> pid <TAB> gid <TAB> name <TAB> description
Decryption as shadPS4's trp.cpp: the entry key is AES-128-CBC(trophy key, zero IV) of the
NP communication ID padded to 16 bytes; each ESFM entry is a 16-byte IV plus AES-128-CBC data.
"""
import argparse
import json
import os
from pathlib import Path
import struct
import sys
import xml.etree.ElementTree as ET

# ---- AES-128 (FIPS-197), enough for a few kilobytes of trophy data ----
SBOX = bytearray(256)
INV_SBOX = bytearray(256)


def _init_sbox():
    p = q = 1
    while True:
        p = p ^ ((p << 1) & 0xff) ^ (0x1b if p & 0x80 else 0)  # p * 3 in GF(2^8)
        q ^= q << 1
        q ^= q << 2
        q ^= q << 4
        q &= 0xff
        if q & 0x80:
            q ^= 0x09  # q / 3
        x = q ^ ((q << 1) | (q >> 7)) ^ ((q << 2) | (q >> 6)) ^ ((q << 3) | (q >> 5)) ^ ((q << 4) | (q >> 4))
        SBOX[p] = (x ^ 0x63) & 0xff
        if p == 1:
            break
    SBOX[0] = 0x63
    for i, v in enumerate(SBOX):
        INV_SBOX[v] = i


_init_sbox()


def _xtime(a):
    return ((a << 1) ^ 0x1b) & 0xff if a & 0x80 else a << 1


def _mul(a, b):
    r = 0
    while b:
        if b & 1:
            r ^= a
        a = _xtime(a)
        b >>= 1
    return r


def expand_key(key):
    words = [list(key[i:i + 4]) for i in range(0, 16, 4)]
    rcon = 1
    for i in range(4, 44):
        t = list(words[i - 1])
        if i % 4 == 0:
            t = [SBOX[b] for b in t[1:] + t[:1]]
            t[0] ^= rcon
            rcon = _xtime(rcon)
        words.append([a ^ b for a, b in zip(words[i - 4], t)])
    return [sum(words[r * 4:r * 4 + 4], []) for r in range(11)]


def _shift(state, inverse):
    out = bytearray(16)
    for c in range(4):
        for r in range(4):
            src = (c - r) % 4 if inverse else (c + r) % 4
            out[c * 4 + r] = state[src * 4 + r]
    return out


def encrypt_block(rounds, block):
    s = bytearray(a ^ b for a, b in zip(block, rounds[0]))
    for n in range(1, 11):
        s = _shift(bytearray(SBOX[b] for b in s), False)
        if n != 10:
            m = bytearray(16)
            for c in range(4):
                a = s[c * 4:c * 4 + 4]
                for r in range(4):
                    m[c * 4 + r] = (_mul(a[r], 2) ^ _mul(a[(r + 1) % 4], 3) ^ a[(r + 2) % 4] ^ a[(r + 3) % 4])
            s = m
        s = bytearray(a ^ b for a, b in zip(s, rounds[n]))
    return bytes(s)


def decrypt_block(rounds, block):
    s = bytearray(a ^ b for a, b in zip(block, rounds[10]))
    for n in range(9, -1, -1):
        s = bytearray(INV_SBOX[b] for b in _shift(s, True))
        s = bytearray(a ^ b for a, b in zip(s, rounds[n]))
        if n:
            m = bytearray(16)
            for c in range(4):
                a = s[c * 4:c * 4 + 4]
                for r in range(4):
                    m[c * 4 + r] = (_mul(a[r], 14) ^ _mul(a[(r + 1) % 4], 11) ^ _mul(a[(r + 2) % 4], 13)
                                    ^ _mul(a[(r + 3) % 4], 9))
            s = m
    return bytes(s)


def cbc_decrypt(key, iv, data):
    rounds = expand_key(key)
    out = bytearray()
    for i in range(0, len(data) - len(data) % 16, 16):
        block = data[i:i + 16]
        out += bytes(a ^ b for a, b in zip(decrypt_block(rounds, block), iv))
        iv = block
    return bytes(out)


# ---- trophy00.trp ----
def read_trp(path):
    """{entry name: bytes} of a TRP file (big-endian header, 64-byte entries)."""
    data = path.read_bytes()
    magic, _, _, count, entry_size = struct.unpack('>IIQII', data[:24])
    if magic != 0xDCA24D00 or entry_size != 64:
        raise ValueError(f'{path}: not a trophy file')
    entries = {}
    for i in range(count):
        entry = data[0x60 + i * 64:0x60 + (i + 1) * 64]
        name = entry[:32].split(b'\0')[0].decode('ascii', 'replace')
        offset, size = struct.unpack('>QQ', entry[32:48])
        if offset + size > len(data):
            raise ValueError(f'{path}: entry {name} out of bounds')
        entries[name] = data[offset:offset + size]
    return entries


def np_comm_id(game):
    """NPWRnnnnn_nn from sce_sys/npbind.dat (the trophy set ID)."""
    try:
        data = (game / 'sce_sys' / 'npbind.dat').read_bytes()
    except OSError:
        return ''
    at = data.find(b'NPWR')
    return data[at:at + 12].decode('ascii') if at >= 0 else ''


def trophy_key(keys_file):
    # lbppc (merge X2): LBPPC_TROPHY_KEY, or their LBP3_TROPHY_KEY. The key is the player's own: never shipped, never
    # written to a log or a report.
    text = os.environ.get('LBPPC_TROPHY_KEY', '') or os.environ.get('LBP3_TROPHY_KEY', '')
    if not text and keys_file:
        try:
            keys = json.loads(Path(keys_file).read_text())
            text = keys.get('TrophyKeySet', {}).get('ReleaseTrophyKey', '')
        except (OSError, ValueError, AttributeError):
            text = ''
    try:
        key = bytes.fromhex(text.strip())
    except ValueError:
        return None
    return key if len(key) == 16 else None


def decrypt_esfm(key, comm_id, data):
    """The XML text of an ESFM entry, or None when the key does not fit."""
    if len(data) <= 16:
        return None
    entry_key = encrypt_block(expand_key(key), comm_id.encode('ascii').ljust(16, b'\0')[:16])
    plain = cbc_decrypt(entry_key, data[:16], data[16:])
    end = plain.rfind(b'>')
    if end < 0 or not plain.lstrip().startswith(b'<'):
        return None
    return plain[:end + 1].decode('utf-8', 'replace')


def clean(text):
    return ' '.join((text or '').split())


def write_list(xml, comm_id, path):
    root = ET.fromstring(xml)
    lines = ['\t'.join(('title', comm_id, clean(root.findtext('title-name')),
                        clean(root.findtext('title-detail'))))]
    for node in root.iter('trophy'):
        lines.append('\t'.join((str(int(node.get('id', '0'))), (node.get('ttype') or '?')[:1],
                                '1' if node.get('hidden') == 'yes' else '0', node.get('pid', '-1'),
                                node.get('gid', '-1'), clean(node.findtext('name')),
                                clean(node.findtext('detail')))))
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    return len(lines) - 1


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('game', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--keys', help="shadPS4-style keys.json with TrophyKeySet.ReleaseTrophyKey")
    parser.add_argument('--console-dir', type=Path,
                        help="folder with <NP comm ID>/TROPHY.TRP copied from a PS4's /user/trophy/conf: "
                             "the installed (newest, DLC included) trophy set, used instead of the game's")
    parser.add_argument('--quiet', action='store_true',
                        help="trophies are off (lbp3.ini trophies): prepare the files without messages")
    args = parser.parse_args()
    say = (lambda *a, **k: None) if args.quiet else print
    comm_id = np_comm_id(args.game)
    trp = args.game / 'sce_sys' / 'trophy' / 'trophy00.trp'
    console = args.console_dir / comm_id / 'TROPHY.TRP' if args.console_dir and comm_id else None
    if console and console.is_file():
        trp = console
    out = args.out / 'trophy'
    if not trp.is_file():
        return 0
    entries = read_trp(trp)
    out.mkdir(parents=True, exist_ok=True)
    # Pictures of a previously used, larger set must not count as trophies of this one.
    names = {name.upper() for name in entries}
    for old in out.glob('*.PNG'):
        if old.name not in names:
            old.unlink()
    for name, data in entries.items():
        if name.upper().endswith('.PNG'):
            target = out / name.upper()
            if not target.is_file() or target.stat().st_size != len(data):
                target.write_bytes(data)
    listing = out / 'trophies.txt'
    say(f'Trophies: {sum(n.startswith("TROP") and n.endswith(".PNG") for n in names)} pictures from {trp}',
        flush=True)
    key = trophy_key(args.keys)
    xml = decrypt_esfm(key, comm_id, entries.get('TROP.ESFM', b'')) if key and comm_id else None
    if xml:
        count = write_list(xml, comm_id, listing)
        say(f'Trophies: {count} in {comm_id}', flush=True)
    else:
        # Only the title line: the runtime still keeps unlocks under the right NP comm ID.
        listing.write_text('\t'.join(('title', comm_id, '', '')) + '\n', encoding='utf-8')
        say('Trophies: no trophy key (LBP3_TROPHY_KEY or keys.json), so no names or grades'
            if not key else 'Trophies: the trophy key does not decrypt this trophy file', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
