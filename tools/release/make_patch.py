"""Describes a signed Redux APK as "these ranges of the original APK plus these bytes".

    python -I make_patch.py <original.apk> <signed-redux.apk> <version> <out.patch>

The patch holds only what is ours and the zip tables: no file of the game. The
site (site/index.html) applies it on the player's own copy of the original.
Format: "REDUXP1\\n", u32 length of the JSON header, the header, the bytes.
Header ops: [1, offset, size] copies from the original, [0, size] takes the next bytes.
"""
import hashlib
import json
import os
import struct
import sys
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from repack import MAIN, raw, sha256  # noqa: E402


def main(original, redux, version, out):
    have = {}
    with open(original, 'rb') as f, zipfile.ZipFile(original) as z:
        for info in z.infolist():
            pos, size = raw(f, info)
            if size >= 64:
                f.seek(pos)
                have[hashlib.sha256(f.read(size)).digest()] = pos
    ops, literal, names = [], bytearray(), []
    total = os.path.getsize(redux)
    with open(redux, 'rb') as f, zipfile.ZipFile(redux) as z:
        def insert(start, end):
            if end > start:
                f.seek(start)
                literal.extend(f.read(end - start))
                if ops and ops[-1][0] == 0:
                    ops[-1][1] += end - start
                else:
                    ops.append([0, end - start])

        done = 0
        for info in sorted(z.infolist(), key=lambda i: i.header_offset):
            pos, size = raw(f, info)
            f.seek(pos)
            at = have.get(hashlib.sha256(f.read(size)).digest()) if size >= 64 else None
            insert(done, pos if at is not None else pos + size)
            if at is not None:
                ops.append([1, at, size])
            elif size >= 64:
                names.append(info.filename)
            done = pos + size
        insert(done, total)
    ours = [n for n in names if n != MAIN and not n.startswith('META-INF/')]
    if ours:
        raise SystemExit(f'files of the game would end up in the patch: {ours[:5]}')
    header = json.dumps({
        'version': version, 'source': {'size': os.path.getsize(original), 'sha256': sha256(original)},
        'target': {'size': total, 'sha256': sha256(redux)}, 'ops': ops}, separators=(',', ':')).encode()
    with open(out, 'wb') as o:
        o.write(b'REDUXP1\n' + struct.pack('<I', len(header)) + header + literal)
    print(f'{out}: {os.path.getsize(out)} bytes for an APK of {total}')


if __name__ == '__main__':
    if len(sys.argv) != 5:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
