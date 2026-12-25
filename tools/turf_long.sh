#!/bin/sh
# tools/turf_long.sh VBLANKS INPUTS:DSW...: tools/turfmast_long.txt, the functions of turfmast that run in steps of more
# than one VBlank and so count their cycles in the native code without time (tools/native68k.py LONG;
# docs/TURFMAST_NATIVO.md, "Los pasos largos"). A host program where every function counts (NATIVE_CYCPROF=1,
# build/p1/cp/p1boot; HOST= for tools/turf_vb.py: that program against a capture) plays each file of inputs (p1boot's,
# by VBlank) from power-on for VBLANKS VBlanks and writes the functions, with their cycles, of each step of more than
# a frame (P1_CYCMIN); the list is their union. KEEP=1: with that program as it is.
# With no file: the program alone.
set -e
cd "$(dirname "$0")/.."; n=${1:-0}; [ $# = 0 ] || shift
O=build/p1/cp; T=${T:-/dev/shm/turf_long}; mkdir -p $O/o "$T"
CF="-O1 -w -DM68K_BUS32 -DGAME_TURFMAST -DP1_CYCPROF -I src -I tools/recomp -I build"
if [ -z "$KEEP" ]; then
  GAME=turfmast NATIVE_MAXSPAN=160 NATIVE_CYCPROF=1 NATIVE_NOTIME=1 python3 tools/native68k.py --game turfmast \
    --trace $(ls build/cov/*/pcs.jsonl) build/p1/turfmast_ptr.jsonl --out $O/turf.c | tail -1
  cc $CF -DNATIVE -DNAT_NOTIME -DNAT_NOINTERP -c $O/turf.c -o $O/o/t.o
  for f in native/p1hw neo/upd4990a audio/snd_proto lspc; do cc $CF -c src/$f.c -o $O/o/$(basename $f).o; done
  cc $CF -o $O/p1boot tools/recomp/p1boot.c $O/o/*.o -lm
fi
[ $# -gt 0 ] || exit 0
rm -f "$T"/steps-*.txt; k=0
for x in "$@"; do k=$((k+1)); echo "$k ${x%:*} ${x##*:}"; done | xargs -P 4 -L 1 sh -c \
  'P1_CYCOUT=$2/steps-$3.txt P1_DSW=$5 $0/p1boot build/prog/p68k.bin build/rom/sp-s2.sp1 "$4" $1 > /dev/null 2> $2/log-$3 || { echo "$4: $(tail -1 $2/log-$3)"; }' $O $n "$T"
python3 - "$T" <<'P' > "$T/list"
import collections,glob,sys
n=collections.Counter(); c=collections.Counter()
for p in glob.glob(sys.argv[1]+'/steps-*.txt'):
    for l in open(p):
        q=l.split()
        if not l.endswith('\n') or len(q)<4 or int(q[0])<531: continue   # (531: the game's first step; before it, the BIOS)
        for x in q[3:]: a,v=x.split(':'); a=int(a,16); n[a]+=1; c[a]=max(c[a],int(v))
print('# functions that run in steps of more than one VBlank (tools/turf_long.sh): entry, such steps, most cycles in one')
for a in sorted(n): print('%06X %d %d'%(a,n[a],c[a]))
P
cp "$T/list" tools/turfmast_long.txt; grep -vc '^#' tools/turfmast_long.txt
