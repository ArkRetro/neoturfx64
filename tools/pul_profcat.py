#!/usr/bin/env python3
"""tools/pul_profcat.py NM LOG: the KOF PROF samples of a make KOF_PROF=a,b log by part (68000 native, interpreter, VRAM copies,
scheduler, lspc, RDP/RSP, sound, decompression, logging); NM: mips64-elf-nm -n of the same ELF."""
import sys, bisect, re, collections
syms = sorted((int(l.split()[0], 16), l.split()[2]) for l in open(sys.argv[1]) if len(l.split()) >= 3)
addrs = [a for a, _ in syms]; per = collections.Counter(); S = 0
for l in open(sys.argv[2], errors='replace'):
    m = re.match(r'KOF PROF ([0-9a-f]{8}) (\d+)', l)
    if m:
        i = bisect.bisect_right(addrs, int(m[1], 16)) - 1; per[syms[i][1]] += int(m[2])
    m = re.match(r'KOF PROF samples=(\d+)', l)
    if m: S = int(m[1])
cats = [('68000 nativo (nf_*, nat_*_bus)', r'^(nf_|nat_[rw]\d|nat_.*bus|nf\d)'),
        ('68000 interpretado (ix_*, nat_exact, opcode_at, nat_find)', r'^(ix_|nat_exact|opcode_at|nat_find|m68k_)'),
        ('copias a VRAM (nh_vrun, nhw_vram_*)', r'^(nh_|nhw_vram)'),
        ('nhw resto', r'^(nhw_|frames_end|log_lines|wlog|read16|write16|video_[rw]|port_word|snapshot)'),
        ('planificador (neo_sched/nsched)', r'^(ns_|ne_|n_|tl_|head|slice|execute_timers|sched_|run_to|flush)'),
        ('vídeo lspc (armado)', r'^(lspc_|new_item|item_|chain_items|parse_scb3|spr_cache|colour_|fix_)'),
        ('vídeo RDP/RSP', r'^(rdp_|rsp_)'),
        ('sonido (Z80, YM2610)', r'^(z80_|z_run|ym2610|ym_|snd_|adpcm)'),
        ('descompresión', r'decompress'),
        ('printf/registro (diagnóstico)', r'(printf|sfvwrite|isviewer|debugf|__s|_write)'),
        ('libc mem*/caché', r'^(mem|data_cache|cache_|inst_cache)')]
tot = collections.Counter(); rest = collections.Counter()
for k, v in per.items():
    for name, rx in cats:
        if re.search(rx, k): tot[name] += v; break
    else: rest[k] += v
mapped = sum(per.values())
print(f'samples {S}, in the top 1000 buckets {mapped}')
for name, _ in cats: print(f'{100*tot[name]/S:5.1f}%  {name}')
print(f'{100*sum(rest.values())/S:5.1f}%  otros: ' + ', '.join(f'{k} {100*v/S:.1f}' for k, v in rest.most_common(8)))
