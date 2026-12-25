#!/bin/sh
# tools/pul_validate.sh REV: the milestone check of Pulstar for a branch or commit (lane C), PASS or FAIL, under 1 h.
#   1. the 22 captures of tools/native_traces_pulstar.txt on the host (tools/check_native.sh NATIVE_FD_C=1, from
#      power-on): each EQUAL BY FRAME. chain_boot, chain_attract, chain_play_s2 and chain_game_s4 run with
#      NATIVE_SND_CFLAGS=-DSND_AREC_CHECK (the sound's register chip against the chip, docs/AUDIO.md P6): every
#      "arec:" line with 0 different samples and 0 status differences.
#   2. tools/pul_cadence.sh NFD_TABLES=1 on those runs (NATIVE_CAD=1): the logic cadence per IRQ equal to MAME's.
#   3. in ares (display PUL_DISPLAY, default 94): pulstar-native-check.z64 of chain_boot_vid (283/283 pictures,
#      cycles_bad, ram_bad and lost 0) and of chain_play_s1 to frame 3000 (KOF_END_FRAME=3000: cycles and the CRC
#      of the work RAM at every IRQ, cycles_bad 0, ram_bad 0), no KOF ERROR.
#   4. PUL_LONG=1 only (the milestones, some 50 min more): the replay cartridge of chain_ending's inputs from power-on
#      (KOF_REPLAY, with the capture's power-on date in its romfs: tools/replay_calendar.py) in ares to frame
#      PUL_LONG_END (default 37000), its sound commands of frames PUL_LONG_FROM (35000) to there against MAME's in
#      chain_game_s2 (tools/pul_latchcmp.py: same values, same 68000 cycles): LATCH EQUAL. The replay goes by in
#      segments of at most 3300 s chained by ares states (as tools/pul_bench.sh); the cartridge linked with the
#      I-cache layout of PUL_REF, as the release (PUL_LONG_NOLAYOUT=1: without it, GAME_LAYOUT=).
# How: REV's tree in build/val/SHA by tools/pul_tree.sh (a git worktree; REV's native code made again with REV's
# recompiler; the ROM-derived inputs, the captures and the traces from PUL_REF, default /home/user/pul-b, only read).
# PUL_JOBS (default 4): processes at a time: PUL_JOBS-2 plain host jobs and the AREC one (each in a copy of the tree),
# and the N64 builds, then their two ares runs.
# Results: build/val/SHA/out/ (one log per part) and the verdict on the last line; exit 0 on PASS.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
REV=${1:?usage: tools/pul_validate.sh BRANCH-OR-COMMIT}
SHA=$(git -C "$ROOT" rev-parse --short=7 "$REV^{commit}") || exit 2
REF=${PUL_REF:-/home/user/pul-b}; J=${PUL_JOBS:-4}; DISP=${PUL_DISPLAY:-94}
LF=${PUL_LONG_FROM:-35000}; LE=${PUL_LONG_END:-37000}
V=$ROOT/build/val/$SHA; OUT=$V/out
free_gb() { df -Pk "$ROOT" | awk 'NR==2{print int($4/1048576)}'; }
[ "$(free_gb)" -ge 3 ] || { echo "pul_validate: under 3 GB free"; exit 2; }
T0=$(date +%s)
el() { echo "$(( $(date +%s) - T0 ))s"; }

# ---- the tree (tools/pul_tree.sh: REV's worktree, PUL_REF's ROM-derived inputs, REV's native code made again)
mkdir -p "$(dirname "$V")"
echo "pul_validate $REV = $SHA ($(git -C "$ROOT" log -1 --format=%s "$SHA" | cut -c1-70))"
N=$(PUL_REF=$REF sh "$ROOT/tools/pul_tree.sh" "$SHA" "$V") || { echo "$N"; echo "VERDICT $SHA: FAIL"; exit 1; }
mkdir -p "$OUT" "$V/build/cad"; cd "$V" || exit 2
echo "[$(el)] tree ready, $N (against PUL_REF's)"
# MAME's cadence tables: made once per capture, kept in ROOT/build/cad
for c in $(grep -v '^#' tools/native_traces_pulstar.txt); do
  [ -s "$ROOT/build/cad/$c.mame" ] || (cd "$ROOT" && mkdir -p build/cad && python3 tools/pul_cadence.py mame "$REF/build/cap/$c" build/cad/$c.mame 2> build/cad/$c.mame.sum)
  ln -sfn "$ROOT/build/cad/$c.mame" build/cad/; ln -sfn "$ROOT/build/cad/$c.mame.sum" build/cad/
done


# ---- the host build once (its objects are copied into each job's tree)
NATIVE_FD_C=1 NATIVE_CAD=1 NATIVE_SND_CFLAGS=-DSND_AREC_CHECK sh tools/check_native.sh chain_boot > "$OUT/host_chain_boot.log" 2>&1
echo "[$(el)] host build and chain_boot done"
ALL=$(grep -v '^#' tools/native_traces_pulstar.txt | grep -vx chain_boot)
AREC="chain_attract chain_play_s2 chain_game_s4"
PLAIN=$(for c in $ALL; do echo "$AREC" | tr ' ' '\n' | grep -qx $c || echo $c; done)
HJ=$(( J > 2 ? J - 2 : 1 ))   # plain host jobs; one slot for the AREC job, one for the N64 builds and ares
jobtree() {   # a copy of the tree for job $1, without the cartridge builds
  D=$V.j$1; rm -rf "$D"; mkdir -p "$D"
  tar -C "$V" --exclude=./build/pulstar --exclude='./*.z64' --exclude='./build/ares-*' --exclude='./build/*.elf' --exclude='./build/*.dfs' \
      --exclude=./build/kof98 --exclude=./out -cf - . | tar -C "$D" -xf -
}
i=0; PIDS=
for g in $(seq 1 $HJ); do jobtree $g; done
jobtree a
# the plain captures round-robin over the host jobs, the AREC ones in their own job (another snd_cpu.o)
for g in $(seq 1 $HJ); do
  caps=$(echo $PLAIN | tr ' ' '\n' | awk -v g=$g -v n=$HJ 'NR % n == g % n')
  (cd $V.j$g && NATIVE_FD_C=1 NATIVE_CAD=1 sh tools/check_native.sh $caps > "$OUT/host_j$g.log" 2>&1; echo "[$(el)] host job $g done") &
  PIDS="$PIDS $!"
done
(cd $V.ja && NATIVE_FD_C=1 NATIVE_CAD=1 NATIVE_SND_CFLAGS=-DSND_AREC_CHECK sh tools/check_native.sh $AREC > "$OUT/host_arec.log" 2>&1; echo "[$(el)] host AREC job done") &
PIDS="$PIDS $!"

# the display, started here and left running if it is not up: a runner that starts it stops it when it ends,
# which would take the other ares runs on it down
DISPLAY=:$DISP xdotool getdisplaygeometry > /dev/null 2>&1 || { setsid Xvfb :$DISP -screen 0 1024x768x24 -ac -nolisten tcp > /dev/null 2>&1 & sleep 2; }
# ---- the N64 check cartridges (one after the other: they share the check romfs), then both ares runs at once
(
  for k in bv p1; do
    if [ $k = bv ]; then C=chain_boot_vid; E=; else C=chain_play_s1; E=3000; fi
    rm -f build/pulstar/romfs-ncheck/irq.bin
    make -j2 pulstar-native-check.z64 GAME_CHECK_CAP=$C KOF_END_FRAME=$E > "$OUT/n64_$k.make.log" 2>&1 \
      && cp pulstar-native-check.z64 "$OUT/check_$k.z64" || echo "n64 $k: build failed" > "$OUT/ares_$k.log"
  done
  if [ "${PUL_LONG:-}" = 1 ]; then
    LAY=; [ "${PUL_LONG_NOLAYOUT:-}" = 1 ] && LAY=GAME_LAYOUT=   # the release's I-cache layout unless asked
    make -j2 pulstar-native.z64 $LAY KOF_REPLAY=build/cap/chain_ending/inputs.txt KOF_REPLAY_ROM=1 KOF_FRAME_LOG=1 \
      KOF_REPLAY_HASH=1 KOF_LATCH_LOG=$LF:$LE > "$OUT/n64_long.make.log" 2>&1 && cp pulstar-native.z64 "$OUT/long.z64" \
      || echo "n64 long: build failed" > "$OUT/long.log"
  fi
  echo "[$(el)] check cartridges built"
  ares_check() {   # $1: bv or p1
    k=$1; [ -f "$OUT/check_$k.z64" ] || return
    if [ $k = bv ]; then C=chain_boot_vid; else C=chain_play_s1; fi
    timeout 2400 python3 tools/test_kof98_ares.py --rom "$OUT/check_$k.z64" --display $DISP --timeout 2300 --capture build/cap/$C \
      --out build/ares-val-$k > "$OUT/ares_$k.log" 2>&1; rm -f "$OUT/check_$k.z64"; echo "[$(el)] ares $k done"
    # the cartridge's KOF LIVE cache_slots line (its full ares log stays in the tree): kept in slots.txt, the verdict needs it
    sl=$(grep -raoh -m1 'cache_slots=[0-9]*' build/ares-val-$k 2>/dev/null | head -1); echo "$k ${sl:-missing}" >> "$OUT/slots.txt"
  }
  if [ -f "$OUT/long.z64" ]; then
    # two emulators at most: the long replay beside the check cartridges, one after the other
    (ares_check bv; ares_check p1) &
    (B=$V/build/ares-long; mkdir -p "$B"; s=0; last=0
     while [ "$last" -lt "$LE" ] && [ $s -lt 3 ]; do
       s=$((s + 1)); st=$(ls -t "$OUT"/long_state.* 2>/dev/null | head -1 || true)
       env ARES_STATE_SAVE=$OUT/long_state ARES_STATE_SAVE_RUNS=$(seq -s, 12000 12000 600000) ${st:+ARES_STATE_LOAD=$st} \
         KOF_EMULATOR=$REF/build/ares-rsp/emu timeout 3400 python3 tools/test_pulstar_ares.py replay --rom "$OUT/long.z64" \
         --display $DISP --base "$B" --until $LE --timeout 3300 > "$OUT/long_seg$s.out" 2>&1
       cp "$B/replay/ares.log" "$OUT/long_seg$s.log" 2>/dev/null || : > "$OUT/long_seg$s.log"
       n=$(grep -ao 'KOF FT [0-9]*' "$OUT/long_seg$s.log" | tail -1 | cut -d' ' -f3); last=${n:-0}
       ls -t "$OUT"/long_state.* 2>/dev/null | tail -n +3 | xargs -r rm -f
     done
     python3 tools/pul_latchcmp.py build/cap/chain_game_s2 $LF $LE "$OUT"/long_seg*.log > "$OUT/long.log" 2>&1
     echo "replay to frame $last in $s segments" >> "$OUT/long.log"
     rm -f "$OUT"/long_state.* "$OUT/long.z64"; echo "[$(el)] long replay done") &
    wait
  else
    for k in bv p1; do ares_check $k & done
    wait
  fi
) &
PIDS="$PIDS $!"
wait $PIDS

# ---- cadence on the tables the host runs wrote
for d in $V.j*; do cp -p $d/build/cad/*.nfd build/cad/ 2>/dev/null; done
caps=$(grep -v '^#' tools/native_traces_pulstar.txt)
NFD_TABLES=1 sh tools/pul_cadence.sh $caps > "$OUT/cadence.log" 2>&1; cst=$?

# ---- verdict
fail=0; rep() { printf '%-28s %s\n' "$1" "$2"; }
for c in $caps; do
  l=$(cat "$OUT"/host_*.log | grep -m1 "^$c: \(EQUAL BY FRAME\|DIFFERENT\|FAILED\)" || echo "$c: no result")
  case "$l" in *"EQUAL BY FRAME") ;; *) fail=1;; esac; rep "host $c" "${l#*: }"
done
AL="$OUT/host_chain_boot.log $OUT/host_arec.log"
na=$(cat $AL | grep -c '^arec: [0-9]* batches'); nbad=$(cat $AL | grep '^arec: ' | grep -cv ' 0 differ')
nst=$(cat $AL | grep '^arec: [0-9]* batches' | grep -cv 'status differs 0 times (block chip against the chip: 0)')
[ "$na" -eq 4 ] && [ "$nbad" -eq 0 ] && [ "$nst" -eq 0 ] || fail=1
rep "sound AREC" "$na of 4 captures, $nbad lines with differences, $nst with status differences"
nc=$(grep -c ': nathost ' "$OUT/cadence.log")
[ $cst -eq 0 ] && [ "$nc" -ge 22 ] || fail=1; rep "cadence" "$( [ $cst -eq 0 ] && echo EQUAL || echo DIFF) ($nc nathost tables)"
bvl=$(grep 'KOF LIVE checks' "$OUT/ares_bv.log" | tail -1); bvp=$(grep '^pictures:' "$OUT/ares_bv.log" | tail -1)
echo "$bvp" | grep -q '^pictures: 283/283 equal' && echo "$bvl" | grep -q 'cycles_bad=0 ram_checks=[0-9]* ram_bad=0 ' && echo "$bvl" | grep -q ' lost=0 ' \
  && ! grep -q 'KOF ERROR' "$OUT/ares_bv.log" || fail=1
rep "ares chain_boot_vid" "${bvp:-no result}; $(echo "$bvl" | grep -o 'cycles_bad=[0-9]*\|ram_bad=[0-9]*\|lost=[0-9]*' | tr '\n' ' ')$(grep -m1 -o 'KOF ERROR.*' "$OUT/ares_bv.log")"
p1l=$(grep 'KOF LIVE checks' "$OUT/ares_p1.log" | tail -1)
echo "$p1l" | grep -q 'cycles_bad=0 ram_checks=[0-9]* ram_bad=0 ' && ! grep -q 'KOF ERROR' "$OUT/ares_p1.log" || fail=1
rep "ares chain_play_s1 to 3000" "$(echo "$p1l" | grep -o 'irqs=[0-9]*\|cycles_bad=[0-9]*\|ram_checks=[0-9]*\|ram_bad=[0-9]*' | tr '\n' ' ')$(grep -m1 -o 'KOF ERROR.*' "$OUT/ares_p1.log")"
# cache_slots of each cartridge run in ares (KOF LIVE at boot): a missing line fails, and the play_s1 check cartridge
# needs 256 at least
[ "${PUL_LONG:-}" = 1 ] && { sl=$(grep -aoh -m1 'cache_slots=[0-9]*' "$OUT"/long_seg*.log 2>/dev/null | head -1); echo "long ${sl:-missing}" >> "$OUT/slots.txt"; }
for k in bv p1 $( [ "${PUL_LONG:-}" = 1 ] && echo long); do grep -q "^$k cache_slots=[0-9]" "$OUT/slots.txt" 2>/dev/null || fail=1; done
p1s=$(sed -n 's/^p1 cache_slots=//p' "$OUT/slots.txt" 2>/dev/null | tail -1); [ "${p1s:-0}" -ge 256 ] || fail=1
rep "cache_slots" "$(tr '\n' ' ' < "$OUT/slots.txt" 2>/dev/null)(play_s1 >= 256)"
if [ "${PUL_LONG:-}" = 1 ]; then
  grep -q '^LATCH EQUAL' "$OUT/long.log" 2>/dev/null || fail=1
  rep "ares replay $LF-$LE (long)" "$(grep -m1 '^LATCH' "$OUT/long.log" 2>/dev/null || echo no result); $(tail -1 "$OUT/long.log" 2>/dev/null)"
fi
for d in $V.j*; do rm -rf "$d"; done
echo "[$(el)] logs in $OUT"
[ $fail = 0 ] && { echo "VERDICT $SHA: PASS"; exit 0; } || { echo "VERDICT $SHA: FAIL"; exit 1; }
