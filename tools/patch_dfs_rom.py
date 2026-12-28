#!/usr/bin/env python3
"""tools/patch_dfs_rom.py IN.z64 OUT.z64 WORK_DIR NAME=FILE...: a delivered cartridge with files added to its file system (the last
of the ROM), the program and every other file as they were. The system is extracted with dumpdfs to WORK_DIR (new) and made with
mkdfs again without the new files first: it must be the ROM's own byte by byte."""
import subprocess, sys, struct
from pathlib import Path
B = '/workspace/toolchains/package/opt/libdragon/bin/'
inp, outp, w = sys.argv[1:4]; w = Path(w); w.mkdir(); d = Path(inp).read_bytes()
t = d.find(b'TOC0'); ent = [d[t + 16 + 64 * i:t + 80 + 64 * i] for i in range(16)]
o = next(struct.unpack('>I', e[:4])[0] for e in ent if e[4:].split(b'\0')[0].endswith(b'.dfs')); print('file system at %#x' % o)
(w / 'in.dfs').write_bytes(d[o:]); fs = w / 'fs'; cur = []; n = 0
for l in subprocess.run([B + 'dumpdfs', '-l', w / 'in.dfs'], capture_output=True, text=True, check=True).stdout.splitlines():
    k = (len(l) - len(l.lstrip())) // 2; nm = l.split()[0]; cur = cur[:k]
    if nm.endswith('/'): cur.append(nm[:-1]); continue
    p = '/'.join(cur + [nm]); (fs / p).parent.mkdir(parents=True, exist_ok=True); n += 1
    (fs / p).write_bytes(subprocess.run([B + 'dumpdfs', '-e', w / 'in.dfs', p], capture_output=True, check=True).stdout)
mk = lambda f: (subprocess.run([B + 'mkdfs', w / f, fs], check=True, stdout=subprocess.DEVNULL), (w / f).read_bytes())[1]
same = mk('same.dfs'); assert d[o:o + len(same)] == same and not any(x != 0 and x != 255 for x in d[o + len(same):]), 'not the same made again'
pad = d[-1:] if len(d) > o + len(same) else b'\0'; print(n, 'files, the same made again: %d bytes, then %d of padding' % (len(same), len(d) - o - len(same)))
for a in sys.argv[4:]:
    nm, f = a.split('=', 1); assert not (fs / nm).exists(); (fs / nm).write_bytes(Path(f).read_bytes())
new = d[:o] + mk('out.dfs'); new += pad * (-len(new) % 0x4000); Path(outp).write_bytes(new); print('cartridge %d -> %d bytes' % (len(d), len(new)))
