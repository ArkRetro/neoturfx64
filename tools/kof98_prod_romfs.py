#!/usr/bin/env python3
"""The production romfs of kof98.z64 (Makefile, KOF_SOUND_EXACT unset): the
files of KOF98_ROMFS (tools/build_kof98_romfs.py) without those only the
exact sound side reads (the Z80 ROMs m1.bin / sm1.bin, the 16 MB V-ROM
vrom.bin, the capture's z80io.bin), plus audio/ from filesystem/audio
(tools/build_audio_index.py, tools/pack_audio.py): index.bin, the ADPCM-A
effects' V-ROM ranges (vrom.bin), the FM and set-7 renders, and the songs
given with --music (all with --music all). Files are hard links (ovl.bin is
written by the Makefile in the new directory). ROM-derived: never in git.
The music comes from --music-dir (tools/pack_music.py: <label>.wav64 and,
for a looped Opus song, <label>.loop), AUDIO_DIR by default.
  kof98_prod_romfs.py SRC_ROMFS AUDIO_DIR OUT [--music 20,21,...|all] [--music-dir DIR]"""
import argparse, os, shutil
EXACT_ONLY = {'m1.bin', 'sm1.bin', 'vrom.bin', 'z80io.bin', 'ovl.bin'}
ap = argparse.ArgumentParser()
ap.add_argument('src'); ap.add_argument('audio'); ap.add_argument('out')
ap.add_argument('--music', default=''); ap.add_argument('--music-dir')
a = ap.parse_args()
os.makedirs(os.path.join(a.out, 'audio'), exist_ok=True)
def link(src, dst):
    if os.path.exists(dst): os.remove(dst)
    try: os.link(src, dst)
    except OSError: shutil.copyfile(src, dst)
for f in sorted(os.listdir(a.src)):
    p = os.path.join(a.src, f)
    if f in EXACT_ONLY or not os.path.isfile(p): continue
    link(p, os.path.join(a.out, f))
songs = None if a.music == 'all' else {s.upper() for s in a.music.split(',') if s}
total = {'effects': 0, 'music': 0, 'base': sum(os.path.getsize(os.path.join(a.out, f)) for f in os.listdir(a.out) if os.path.isfile(os.path.join(a.out, f)))}
for old in os.listdir(os.path.join(a.out, 'audio')): os.remove(os.path.join(a.out, 'audio', old))
mdir = a.music_dir or a.audio
for d in sorted({a.audio, mdir}):
    for f in sorted(os.listdir(d)):
        p = os.path.join(d, f)
        if d == a.audio and (f in ('index.bin', 'vrom.bin') or (f.endswith('.wav64') and f[0] in 'af')): kind = 'effects'
        elif d == mdir and f[0] == 'm' and (f.endswith('.wav64') or f.endswith('.loop')) and \
                (songs is None or f[1:].split('.')[0].upper() in songs): kind = 'music'
        else: continue
        link(p, os.path.join(a.out, 'audio', f)); total[kind] += os.path.getsize(p)
print(' '.join('%s=%d' % kv for kv in total.items()))
