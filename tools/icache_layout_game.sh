#!/bin/sh
# tools/icache_layout_game.sh [DISPLAY]: build/native/$GAME_layout.ld (Makefile GAME_LAYOUT), the order of .text of
# $(GAME)-native.z64 for the VR4300's I-cache (tools/icache_layout.py place; docs/CPU.md 10), from line traces of
# ares-cprof (KOF_CPROF_EMULATOR, default build/ares-rsp/emu: ARES_CPROF_ITRACE) on Xvfb display DISPLAY (92) of windows
# of frames of the replay of a capture's inputs (make KOF_REPLAY=build/cap/$CAP/inputs.txt; KOF_LAYOUT_WINDOWS:
# F0:F1:SECONDS, frames F0+1..F1, the run's wall-time limit). Stage 1 of tools/icache_layout.sh (the .text only; the
# data keep the link's own order, offsets 0):
#   - the replay build without a layout (GAME_LAYOUT=), a profile with a dump every 200 emulated ms to find the
#     emulated time of each window (icache_layout.py window), then the line trace of that time;
#   - the traces moved to the diagnostic build (icache_layout.py move) and the layout made for its link map (its plain
#     .text, libc's that the SD card's log pulls in, is the longest of the three), with the replay and release builds
#     as variants: kof_main and the diagnostic's objects (their code changes with
#     KOF_REPLAY and KOF_DIAG) are not placed, the linker puts them after;
#   - the three builds again with the layout; icache_layout.py same: the same .text in all three.
# The result belongs to the exact code it was made from (icache_layout.py check at each link). Never in git: the
# traces (build/native/icache_$GAME/) and the layout.
# The builds are in the product mode (KOF_LIVE=1 KOF_NSCHED=1, the Makefile's for pulstar); KOF_LIVE= KOF_NSCHED= in
# the environment (empty) for the old one. `same --text`: stage 1 places the .text only, the data may move.
set -e
D=${1:-92}
GAME=${GAME:-turfmast}
CAP=${CAP:-chain_play_s1}
EMU=${KOF_CPROF_EMULATOR:-build/ares-rsp/emu}
WINDOWS=${KOF_LAYOUT_WINDOWS:-2340:2400:800 3120:3180:1000}
LAST='(kof_main[^/]*|diag|ai_clock)\.o$'
# the image's hot code one after another (docs/RENDER_PULSTAR.md 7: lspc_build_path, rdp_lspc_job and item_job
# conflict in the I-cache otherwise; lspc_win.c: kof_main's live band sinks, which lspc_build_path calls for every
# sprite), the gap before them chosen for all their lines
TOGETHER=${KOF_LAYOUT_TOGETHER-'(^|/)(rdp_lspc|lspc|lspc_win|spr_cache)\.o\(\.text\.0hot\)$'}
O=build/native/icache_$GAME
LD=build/native/${GAME}_layout.ld
mkdir -p $O
# build NAME [VARS...]: $(GAME)-native.z64 into $O/NAME.{z64,map}
build() {
  n=$1; shift
  rm -f build/$GAME-native.elf
  make -j8 $GAME-native.z64 GAME=$GAME KOF_DIAG= KOF_REPLAY= KOF_PROF= KOF_LIVE=${KOF_LIVE-1} KOF_NSCHED=${KOF_NSCHED-1} "$@"
  cp $GAME-native.z64 $O/$n.z64; cp build/$GAME-native.map $O/$n.map
}
# trace ROM NAME F0 F1 SECONDS: $O/ROM.z64's frames F0+1..F1 into $O/NAME.itr
trace() {
  rm -f $O/$2.fifo; mkfifo $O/$2.fifo
  grep -a '^D ' < $O/$2.fifo > $O/$2.dumps &
  rm -rf $O/ares-$2
  KOF_EMULATOR=$EMU ARES_CPROF=$O/$2.fifo ARES_CPROF_EVERY=200 \
    python3 tools/run_ares.py --rom $O/$1.z64 --display $D --seconds $5 --shot-every 0 --out $O/ares-$2 > /dev/null 2>&1 || true
  wait; rm -f $O/$2.fifo
  ms=$(python3 tools/icache_layout.py window $O/ares-$2/ares.log $O/$2.dumps $3 $4)
  echo "$2: frames $(($3 + 1))-$4 at $ms emulated ms"
  rm -rf $O/ares-$2
  KOF_EMULATOR=$EMU ARES_CPROF=/dev/null ARES_CPROF_EVERY=100000 ARES_CPROF_ITRACE=$O/$2.itr ARES_CPROF_ITRACE_MS=$ms \
    python3 tools/run_ares.py --rom $O/$1.z64 --display $D --seconds $5 --shot-every 0 --out $O/ares-$2 > /dev/null 2>&1 || true
  grep -a 'CPROF itrace done' $O/ares-$2/ares.log
}
RP="KOF_REPLAY=build/cap/$CAP/inputs.txt"
[ "$KOF_LAYOUT_FROM" = 2 ] || {
  build replay "$RP" GAME_LAYOUT=; build release GAME_LAYOUT=; build diag KOF_DIAG=1 GAME_LAYOUT=
  for w in $WINDOWS; do
    IFS=: read f0 f1 to <<E
$w
E
    trace replay replay_$f1 $f0 $f1 $to
  done
}
itr=
for w in $WINDOWS; do
  IFS=: read f0 f1 to <<E
$w
E
  python3 tools/icache_layout.py move $O/replay.map $O/diag.map $O/replay_$f1.itr $O/replay_${f1}_r.itr
  itr="$itr $O/replay_${f1}_r.itr"
done
python3 tools/icache_layout.py place $O/diag.map $LD $itr --last-obj "$LAST" --together "$TOGETHER" --variants $O/replay.map $O/release.map
build freplay "$RP"; build fdiag KOF_DIAG=1; build frelease
python3 tools/icache_layout.py same --text $LD $O/frelease.map $O/freplay.map $O/fdiag.map
rm -f build/$GAME-native.elf $GAME-native.z64 $O/*_r.itr
md5sum $LD $O/replay_*.itr
