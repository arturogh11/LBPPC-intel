"""tools/shader_list.py on synthetic cache folders (no game data): metas a cache wrote with the code check's trailer
(video_core/cache_integrity.h) go in the list without it, and agree with the same metas written without one.
usage: python tests/test_shader_list.py   (from anywhere)"""
import struct
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import shader_list as S  # noqa: E402


def check(condition, message):
    if not condition:
        print('FAIL:', message)
        sys.exit(1)
    print('PASS:', message)


def trailer(h):
    return S.TRAILER_MAGIC + struct.pack('<Q', h)


def read_list(data):
    """(meta names and blobs, key names) from a written list."""
    pos = 8 + 12

    def u32():
        nonlocal pos
        v = struct.unpack_from('<I', data, pos)[0]
        pos += 4
        return v

    def s():
        nonlocal pos
        n = struct.unpack_from('<H', data, pos)[0]
        pos += 2 + n
        return data[pos - n:pos].decode()

    def b():
        n = u32()
        nonlocal pos
        pos += n
        return data[pos - n:pos]

    for _ in range(u32()):
        pos += 8
        s()
        pos += 24
    metas = [(s(), b()) for _ in range(u32())]
    keys = [(s(), b()) for _ in range(u32())]
    return metas, keys


def main():
    program = 0x1122334455667788
    body = struct.pack('<II', 7, 3) + struct.pack('<Q', 0xabc) + bytes(40) + struct.pack('<Q', program)

    # strip_trailer: one trailer off; none, a short blob or a near-miss magic kept.
    check(S.strip_trailer(body + trailer(5)) == body, 'a trailer is stripped')
    check(S.strip_trailer(body) == body, 'a meta without a trailer is kept')
    check(S.strip_trailer(b'BLPSPVH') == b'BLPSPVH', 'a blob shorter than a trailer is kept')
    near = body + b'BLPSPVH2' + bytes(8)
    check(S.strip_trailer(near) == near, 'another magic is not taken for a trailer')

    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        game, a, b = tmp / 'game', tmp / 'a', tmp / 'b'
        for d in (game, a, b):
            d.mkdir()
        name = '0x00000000000000aa'
        # Cache a was written by this build (trailer with its code's hash), cache b by an older one.
        (a / f'{name}.meta').write_bytes(body + trailer(0x1234))
        (b / f'{name}.meta').write_bytes(body)
        (b / f'0x{program:016x}_0_v1.spv').write_bytes(b'\x03\x02\x23\x07' + bytes(16))
        key = struct.pack('<II', 9, 1) + struct.pack('<Q', 0xaa)
        (b / 'c_1.key').write_bytes(key)
        out = tmp / 'list.bin'
        argv = sys.argv
        sys.argv = ['shader_list.py', str(game), str(a), str(b), '-o', str(out)]
        try:
            S.main()
        finally:
            sys.argv = argv
        metas, keys = read_list(out.read_bytes())
        check(metas == [(name, body)], 'the list holds the meta without the collector\'s trailer')
        check([k for k, _ in keys] == ['c_1'], 'the two caches agree: the pipeline using it is kept')
    print('test_shader_list: all checks passed')


if __name__ == '__main__':
    main()
