#!/usr/bin/env python3
"""The manifest of a derived romfs (ROM-derived data, never in git): the MD5 of each file.

  romfs_manifest.py write DIR MANIFEST   MANIFEST: "md5  path" per file of DIR (sorted, recursive), then
                                         "total <md5 of those lines> files=<n>"; DIR/romfs.md5: the KOFROMFS tag line
                                         (it goes into the cartridge with the romfs, where measure scripts find it).
                                         Both rewritten only if they change (their dates then stay), as new
                                         files (the native and check romfs trees hard-link romfs.md5).
  romfs_manifest.py check A B            A, B: a directory or a manifest. The files that differ or are missing;
                                         exit 1 if any.
  romfs_manifest.py rom ROM.z64          the KOFROMFS tag of a cartridge ("none" without one)

romfs.md5 itself is left out of the manifest."""
import hashlib, os, sys
from pathlib import Path

TAG = 'romfs.md5'

def scan(d):
    d = Path(d); out = {}
    for p in sorted(d.rglob('*')):
        if p.is_file() and p.name != TAG:
            h = hashlib.md5()
            with p.open('rb') as f:
                for b in iter(lambda: f.read(1 << 20), b''): h.update(b)
            out[p.relative_to(d).as_posix()] = h.hexdigest()
    return out

def lines(m):
    body = ''.join(f'{h}  {p}\n' for p, h in sorted(m.items()))
    return body + f'total {hashlib.md5(body.encode()).hexdigest()} files={len(m)}\n'

def load(x):
    x = Path(x)
    if x.is_dir(): return scan(x)
    m = {}
    for ln in x.read_text().splitlines():
        if ln.startswith('total '): continue
        h, p = ln.split('  ', 1); m[p] = h
    return m

def put(path, text):
    # a new file each time (os.replace): the native and check romfs trees hold hard links (cp -rlf) to romfs.md5
    path = Path(path)
    if path.exists() and path.read_text() == text: return
    tmp = path.with_name(path.name + '.tmp'); tmp.write_text(text); os.replace(tmp, path)

def main():
    a = sys.argv[1:]
    if len(a) == 3 and a[0] == 'write':
        if not Path(a[1]).is_dir(): return 0
        text = lines(scan(a[1])); total = text.splitlines()[-1]
        put(a[2], text); put(Path(a[1]) / TAG, f'KOFROMFS {total.split()[1]} {total.split()[2]} {Path(a[1]).name}\n')
        return 0
    if len(a) == 3 and a[0] == 'check':
        x, y = load(a[1]), load(a[2]); bad = 0
        for p in sorted(set(x) | set(y)):
            if x.get(p) != y.get(p):
                bad += 1; print(f'{p}: {x.get(p, "missing")} {y.get(p, "missing")}')
        tx, ty = lines(x).splitlines()[-1], lines(y).splitlines()[-1]
        print(f'{a[1]}: {tx}\n{a[2]}: {ty}\n' + (f'{bad} files differ' if bad else 'same files'))
        return 1 if bad else 0
    if len(a) == 2 and a[0] == 'rom':
        print(rom_tag(a[1])); return 0
    print(__doc__); return 2

def rom_tag(rom):
    data = Path(rom).read_bytes(); i = data.find(b'KOFROMFS ')
    return data[i:data.index(b'\n', i)].decode() if i >= 0 else 'KOFROMFS none (built before the romfs manifest)'

if __name__ == '__main__':
    sys.exit(main())
