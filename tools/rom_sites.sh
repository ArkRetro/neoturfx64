#!/bin/sh
# tools/rom_sites.sh CAPTURE...: build/native/$GAME_romsites.txt (tools/native68k.py --rom-sites, tools/gen_native.sh), the
# reads that take the P ROM path inline (native_rt.h nat_r16_rom ...): from the bus helpers' calls on the host
# (tools/check_native.sh NATIVE_BUSSTAT) over the captures, each (size, instruction) whose reads went to the P ROM
# (0x000104-0x0fffff, the bank 0x200000-0x2fffff) at least as often as anywhere else. Any read there still gives the
# same value by either path, so the list only changes the time. Never in git (it is the ROM's code's addresses).
set -e
G=${GAME:-turfmast}
B=build/native/bstat_sites
[ $# -gt 0 ] || { echo "usage: $0 CAPTURE..." >&2; exit 2; }
NATIVE_NSCHED=${NATIVE_NSCHED:-1} NATIVE_BUSSTAT=$B tools/check_native.sh "$@"
python3 - build/native/${G}_romsites.txt $(for c in "$@"; do echo $B.$c; done) <<'P'
import sys
from collections import Counter
rom, allr = Counter(), Counter()
for f in sys.argv[2:]:
    for ln in open(f):
        if ln[0] == '#': sys.exit(f + ': ' + ln.strip())
        k, a, pc, n = ln.split(); k, a, n = int(k, 16), int(a, 16), int(n)
        if k >> 8 != 1: continue
        s = (str(k & 0xff), int(pc, 16)); allr[s] += n
        if 0x104 <= a < 0x100000 or 0x200000 <= a < 0x300000: rom[s] += n
sites = sorted(s for s in rom if 2 * rom[s] >= allr[s])
with open(sys.argv[1], 'w') as o:
    o.write('# tools/rom_sites.sh %s: SIZE PC, the reads at PC that take the P ROM path inline\n' % ' '.join(f.split('.')[-1] for f in sys.argv[2:]))
    for z, pc in sites: o.write('%s %06x\n' % (z, pc))
print('%s: %d sites, %d of %d reads in the P ROM' % (sys.argv[1], len(sites), sum(rom[s] for s in sites), sum(allr.values())))
P
rm -f $(for c in "$@"; do echo $B.$c; done)
