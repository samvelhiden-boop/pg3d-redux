"""Tests for tools/v1115 (load_guard, swap_lib, compare_apks) on the PC.

    python -I -B load_guard_test.py <a Redux APK, only read> <an empty scratch folder>

No APK is made: the packages here hold the dex files and a made-up library only.
"""
import hashlib
import io
import os
import struct
import sys
import zipfile
import zlib

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'tools', 'v1115'))
import compare_apks  # noqa: E402
import load_guard as g  # noqa: E402
import swap_lib  # noqa: E402

count = failed = 0


def ok(what, cond):
    global count, failed
    count += 1
    failed += not cond
    print('PASS ' if cond else 'FAIL ', what)


def fails(f, *args):
    try:
        return f(*args) not in (0, None)
    except (SystemExit, g.GuardError):
        return True


def sealed(b):
    b[12:32] = hashlib.sha1(b[32:]).digest()
    struct.pack_into('<I', b, 8, zlib.adler32(b[12:]))
    return bytes(b)


def cover(files, name, method, target):
    """Moves the method's first try block so that it covers its call of target."""
    d = g.Dex(files[name])
    code = d.code[method]
    unit = next(i for i, m in d.calls(code) if m[1] == target)
    b = bytearray(files[name])
    struct.pack_into('<IH', b, d.tries(code)[0][0], unit, 3)
    return {**files, name: sealed(b)}


def main(apk, scratch):
    with zipfile.ZipFile(apk) as z:
        original = g.app_dexes(z)
    files, name = g.patched(original)

    print('-- the code')
    ok('the original lets Unity start without the mod', g.check(original) != [])
    ok('the patched one does not', g.check(files) == [])
    ok('only one dex changes', [n for n in files if files[n] != original[n]] == [name])
    a, b = original[name], files[name]
    tries = g.Dex(a).tries(g.Dex(a).code[g.LOAD_NATIVE])
    at = tries[0][0] + 4
    diff = [i for i in range(len(a)) if a[i] != b[i]]
    ok('one byte of code changes, besides the checksums', len(a) == len(b) and [i for i in diff if i >= 32] == [at])
    da, db = g.Dex(a), g.Dex(b)
    ca, cb = da.code[g.LOAD_NATIVE], db.code[g.LOAD_NATIVE]
    ok('loadNative has the same instructions', da.body(ca) == db.body(cb))
    ok('the other try blocks are the same', [t[1:] for t in da.tries(ca)][1:] == [t[1:] for t in db.tries(cb)][1:])
    ok('an error of loadLibrary("opg3d") has no handler', not any(s <= 2 < e for _, s, e in db.tries(cb)))
    ok('patching twice is refused', fails(g.patch, b))

    print('-- every other way round is noticed')
    d = g.Dex(b)
    code = d.code[g.LOAD_NATIVE]

    def edited(offset, fmt, *values):
        x = bytearray(b)
        struct.pack_into(fmt, x, offset, *values)
        return {**files, name: sealed(x)}
    ok('the call is gone', g.check(edited(code + 16 + 4, '<HHH', 0, 0, 0)) != [])
    ok('another library is loaded', g.check(edited(code + 16 + 2, '<H', d.strings.index('main'))) != [])
    ok('a jump over the call', g.check(edited(code + 16, '<H', 0x0528)) != [])
    ok('the original try block', g.check(edited(at, '<H', 5)) != [])
    ok('two dex files with UnityPlayer', g.check({**files, 'classes9.dex': b}) != [])
    ok('no UnityPlayer', g.check({n: x for n, x in files.items() if n != name}) != [])
    for method, target in ((('Lcom/pixelgun/MessagingAndPrime31UnityPlayerActivity;', 'onCreate',
                             '(Landroid/os/Bundle;)V'), 'onCreate'),
                           (('Lcom/prime31/UnityPlayerNativeActivity;', 'onCreate',
                             '(Landroid/os/Bundle;)V'), 'onCreate')):
        owner = next(n for n in files if method in g.Dex(files[n]).code)
        ok(f'{method[0]} catches the error', g.check(cover(files, owner, method, target)) != [])
    x = bytearray(b)
    x[1000000] ^= 1
    ok('a damaged dex', fails(g.Dex, bytes(x)))

    print('-- the packaging, on made-up packages')
    os.makedirs(scratch)
    path = lambda n: os.path.join(scratch, n)

    def pack(n, entries):
        with zipfile.ZipFile(path(n), 'w') as z:
            for k, v in entries.items():
                z.writestr(k, v)
        return path(n)

    def unpack(p):
        with zipfile.ZipFile(p) as z:
            return {n: z.read(n) for n in z.namelist()}

    old = {**original, g_lib: b'\x7fELF old', 'res/a': b'a', 'META-INF/X.SF': b's'}
    source = pack('source.zip', old)
    lib, bad = path('good.so'), path('bad.so')
    io.open(lib, 'wb').write(b'\x7fELF' + swap_lib.GATE)
    io.open(bad, 'wb').write(b'\x7fELF without the check')
    out = path('out.zip')
    ok('a library without the restore check is refused', fails(swap_lib.main, source, bad, path('no.zip')))
    ok('... and leaves no package', not os.path.exists(path('no.zip')))
    ok('packing works', not fails(swap_lib.main, source, lib, out))
    made = unpack(out)
    want = {**old, name: b, g_lib: b'\x7fELF' + swap_lib.GATE}
    del want['META-INF/X.SF']
    ok('the package holds exactly the expected files', made == want)
    ok('comparing accepts it', compare_apks.main(source, out) == 0)
    ok('comparing refuses the original dex', fails(compare_apks.main, source, pack('b1.zip', {**made, name: a})))
    ok('comparing refuses another changed file', fails(compare_apks.main, source, pack('b2.zip', {**made, 'res/a': b'b'})))
    ok('comparing refuses a changed other dex',
       fails(compare_apks.main, source, pack('b3.zip', {**made, 'classes.dex': original['classes.dex'] + b'x'})))
    ok('comparing refuses an extra file', fails(compare_apks.main, source, pack('b4.zip', {**made, 'classes9.dex': b'x'})))
    ok('packing a patched one again is refused', fails(swap_lib.main, out, lib, path('twice.zip')))
    for n in os.listdir(scratch):
        os.remove(path(n))
    os.rmdir(scratch)
    print(f'{count} checks, {failed} failed')
    return 1 if failed else 0


g_lib = swap_lib.LIB
if __name__ == '__main__':
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    sys.exit(main(*sys.argv[1:]))
