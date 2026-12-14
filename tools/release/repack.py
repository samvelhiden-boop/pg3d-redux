"""Puts the mod into an original 23.1.3 APK without touching the game's code.

    python -I repack.py <original.apk> <libopg3d.so> <unsigned-out.apk>

The mod takes the name libmain.so, the first library Unity loads; the game's own
libmain.so stays next to it as libmainstock.so and the mod loads it (main.cpp).
Every other entry keeps its compressed bytes, so make_patch.py can refer to them.
Align and sign the result afterwards.
"""
import hashlib
import struct
import sys
import zipfile
import zlib

# com.pixel.gun3d 23.1.3 (268411), arm64-v8a, from APKMirror.
ORIGINAL = 'b77cd1c4'
MAIN = 'lib/arm64-v8a/libmain.so'
STOCK = 'lib/arm64-v8a/libmainstock.so'
MARK = b'libmainstock.so'


def sha256(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def raw(f, info):
    """Position and size of an entry's compressed bytes."""
    f.seek(info.header_offset)
    head = f.read(30)
    if head[:4] != b'PK\3\4':
        raise SystemExit(f'bad local header: {info.filename}')
    n, m = struct.unpack_from('<HH', head, 26)
    return info.header_offset + 30 + n + m, info.compress_size


def signature(name):
    return name.startswith('META-INF/') and name.upper().endswith(('.SF', '.RSA', '.EC', '.DSA', '.MF'))


def main(source, lib, out):
    if not sha256(source).startswith(ORIGINAL):
        raise SystemExit(f'{source} is not the expected original APK')
    with open(lib, 'rb') as f:
        mod = f.read()
    if mod[:4] != b'\x7fELF' or MARK not in mod:
        raise SystemExit(f'{lib} is not a mod library that loads {STOCK}')
    with open(source, 'rb') as f, zipfile.ZipFile(source) as z, open(out, 'wb') as o:
        central = []

        def put(name, method, crc, size, data, date):
            name = name.encode()
            at = o.tell()
            pad = b''
            if method == 0:  # stored entries are read in place
                align = 4096 if name.endswith(b'.so') else 4
                pad = bytes(-(at + 30 + len(name)) % align)
            common = struct.pack('<HHHHHIII', 20, 0x800 if not name.isascii() else 0, method, *date, crc, len(data), size)
            o.write(b'PK\3\4' + common + struct.pack('<HH', len(name), len(pad)) + name + pad + data)
            central.append(b'PK\1\2' + struct.pack('<H', 20) + common
                           + struct.pack('<HHHHHII', len(name), 0, 0, 0, 0, 0, at) + name)

        stock = z.getinfo(MAIN)
        for info in z.infolist():
            if signature(info.filename):
                continue
            y, mo, d, h, mi, s = info.date_time
            date = h << 11 | mi << 5 | s // 2, max(y - 1980, 0) << 9 | mo << 5 | d
            if info.filename == MAIN:
                c = zlib.compressobj(9, zlib.DEFLATED, -15)
                put(MAIN, 8, zlib.crc32(mod), len(mod), c.compress(mod) + c.flush(), date)
            pos, size = raw(f, info)
            f.seek(pos)
            name = STOCK if info is stock else info.filename
            put(name, info.compress_type, info.CRC, info.file_size, f.read(size), date)
        start = o.tell()
        for entry in central:
            o.write(entry)
        o.write(b'PK\5\6' + struct.pack('<HHHHIIH', 0, 0, len(central), len(central), o.tell() - start, start, 0))
    with zipfile.ZipFile(out) as z:
        if z.testzip() is not None:
            raise SystemExit('the new APK is damaged')
    print('ok', out)


if __name__ == '__main__':
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
