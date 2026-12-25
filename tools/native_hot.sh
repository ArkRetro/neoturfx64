#!/bin/sh
# tools/native_hot.sh: the resident part of the native code on the N64 (tools/native68k.py --hot; docs/CPU.md 10,
# "Superposiciones"): the functions that run in at least HOT_MIN (default 0.005) of the interrupts of some capture,
# counted from power-on on the host on nhw (tools/check_native.sh with NATIVE_HOT, which also compares every frame
# with MAME). The rest of the functions stay in the cartridge as overlays. Output: build/native/hot.txt (ROM-derived,
# never in git), one line per function: its PC, the largest fraction of interrupts it ran in and its mean place in the
# order in which the functions first ran in an interrupt (the resident functions' layout: tools/native68k.py).
# HOT_ATTRACT: also the attract with no controls from power-on to that interrupt (default 30000).
#   tools/native_hot.sh [CAPTURE...]   (default: chain_live chain_live7300 chain_play chain_kyo_iori)
# Another game (GAME, tools/check_native.sh's default pulstar): its captures alone (default: every capture with a
# trace in build/trace, the ones the native code is checked on), no attract or random-control runs.
set -e
O=build/native/host
G=${GAME:-turfmast}
if [ $G = kof98 ]; then caps=${*:-chain_live chain_live7300 chain_play chain_kyo_iori}
else caps=${*:-$(ls build/trace/*.jsonl | sed 's|.*/||; s|\..*||' | sort -u | tr '\n' ' ')}; fi
for c in $caps; do rm -f $O/hot.$c; done
NATIVE_HOT=$O/hot tools/check_native.sh $caps
if [ $G = kof98 ]; then
# the attract from power-on with no controls (chain_live's start) on to interrupt HOT_ATTRACT (default 30000): what
# the cartridge runs untouched, its later demo fights included, past the capture's end (a profile only)
NATHOST_HOT=$O/hot.attract NATHOST_LAST=${HOT_ATTRACT:-30000} ./$O/nathost build/prog/p68k.bin build/rom/sp-s2.sp1 \
  build/cap/chain_live /dev/null | head -1
caps="$caps attract"
# HOT_COV: combat with random controls, lane C's tools/cov_run.sh runs (DIR/inputs.txt, the run's last frame in
# DIR/last.txt; copied into build/cov), from chain_play's power-on at cov_run.sh's fixed date (KOF_EPOCH)
CAL=$(TZ=UTC date -d @${KOF_EPOCH:-1796539434} '+%Y %-m %-d %w %-H %-M %-S' | awk '{print $1, $2, $3, $4 + 1, $5, $6, $7}')
for d in ${HOT_COV-build/cov/arc1 build/cov/vsall build/cov/arc9 build/cov/attr build/cov/arcj build/cov/arck2 build/cov/vs10}; do
  n=${d##*/}
  NATHOST_HOT=$O/hot.$n NATHOST_LAST=$(cat $d/last.txt) NATHOST_INPUTS=$d/inputs.txt NATHOST_CALENDAR="$CAL" ./$O/nathost \
    build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/chain_play /dev/null | head -1
  caps="$caps $n"
done
fi
python3 - "${HOT_MIN:-0.005}" $(for c in $caps; do echo $O/hot.$c; done) > build/native/hot.txt <<'PY'
import sys
best = {}; rank = {}; nr = {}
for path in sys.argv[2:]:
    lines = open(path).read().split('\n')
    frames = int(lines[0].split()[1])
    for ln in lines[1:]:
        if ln.strip():
            pc, n, r = ln.split()
            best[pc] = max(best.get(pc, 0), int(n) / frames)
            rank[pc] = rank.get(pc, 0) + int(r); nr[pc] = nr.get(pc, 0) + int(n)
print(f'# tools/native_hot.sh: functions in at least {sys.argv[1]} of the interrupts of {", ".join(p.split(".")[-1] for p in sys.argv[2:])}')
print('# PC, the largest fraction of interrupts it ran in, its mean place in the order of first runs in an interrupt')
for pc in sorted(best, key=lambda p: int(p, 16)):
    if best[pc] >= float(sys.argv[1]): print(f'{pc} {best[pc]:.4f} {rank[pc] / nr[pc]:.1f}')
PY
echo "build/native/hot.txt: $(grep -vc '^#' build/native/hot.txt) functions"
# the interrupts each function ran in, per capture (# CAPTURE FRAMES, then PC start:count ...): the overlay groups'
# profile (tools/native68k.py --ovl-profile)
for c in $caps; do echo "# $c $(head -1 $O/hot.$c | cut -d' ' -f2)"; cat $O/hot.$c.runs; done > build/native/ovl_prof.txt
echo "build/native/ovl_prof.txt: $(grep -vc '^#' build/native/ovl_prof.txt) lines"
