#!/bin/sh
# tools/icache_layout.sh [DISPLAY]: build/native/hot_layout.ld (Makefile NAT_LAYOUT), the order of .text for the
# VR4300's I-cache and the place of the data for its D-cache (tools/icache_layout.py; docs/CPU.md 10), from line traces
# of lane B's ares-cprof (KOF_CPROF_EMULATOR, default /home/user/int-tools/ares-cprof: ARES_CPROF_ITRACE, _DTRACE) on
# Xvfb display DISPLAY (91) of windows of frames (KOF_LAYOUT_WINDOWS: WORKLOAD:F0:F1:TIMEOUT, frames F0+1..F1, the
# run's wall-time limit) of two workloads:
#   - bench: the bench's demo fights (KOF_BENCH_AUTO=4860 KOF_BENCH_FRAMES=12300, no controls); bench:11160:11220,
#     the second fight;
#   - replay: a playtest's replay (make KOF_REPLAY=KOF_REPLAY_LOG, no RAM hash); replay:4200:4260, the slowest window
#     of the clean replay of playtest m1 (docs/PERFORMANCE.md), and replay:5100:5160, the slowest with KOF_MAX_SKIP=1
#     (a scene change in the combat: P ROM pages), and any other that stays slow.
# Each trace is two runs: a profile with a dump every 200 emulated ms to find the emulated time of those frames
# (icache_layout.py window), then the trace of that time.
#   1. .text: the instruction traces are taken without a layout (NAT_LAYOUT=), moved to the release build by section
#      (icache_layout.py move), and the layout is made for the release build's link map (kof98-native.z64 without
#      bench or debug variables), with the data at offset 0 of their 8 KB (icache_layout.py place);
#   2. the data: the data traces are taken with that layout, and icache_layout.py doff finds the offsets of .rodata
#      and .data mod 8 KB that cost the D-cache least; place again with them (the same .text). The instruction traces
#      of these runs give the layout's real I-cache fills.
# The release, replay and bench builds have the same .text and the same data mod 8 KB (icache_layout.py same, run on
# their maps at the end). The result belongs to the exact code it was made from: a change of the native code or of
# the C needs it made again (icache_layout.py check says so at each link).
# Never in git: the traces (build/native/icache/) and the layout; their md5 go in the Makefile's NAT_PROFILE_MD5.
set -e
D=${1:-91}
EMU=${KOF_CPROF_EMULATOR:-/home/user/int-tools/ares-cprof}
RP=${KOF_REPLAY_LOG:?KOF_REPLAY_LOG=<a playtest ares log with its KOF PAD lines>}
WINDOWS=${KOF_LAYOUT_WINDOWS:-bench:11160:11220:9000 replay:4200:4260:300 replay:5100:5160:600}
O=build/native/icache
mkdir -p $O
# build NAME WORKLOAD [NAT_LAYOUT=]: kof98-native.z64 of the workload (release: neither); $O/NAME.{z64,map}
build() {
  case $2 in bench) v="KOF_BENCH_AUTO=4860 KOF_BENCH_FRAMES=12300";; replay) v="KOF_REPLAY=$RP";; *) v=;; esac
  rm -f build/kof98-native.elf
  make -j8 kof98-native.z64 KOF_ROM_SYMBOLS= KOF_BENCH_AUTO= KOF_BENCH_FRAMES= KOF_AUDIO_PROF= KOF_PROF= $v $3
  cp kof98-native.z64 $O/$1.z64; cp build/kof98-native.map $O/$1.map
}
# trace ROM NAME F0 F1 TIMEOUT [DTRACE]: $O/ROM.z64's frames F0+1..F1 into $O/NAME.itr (and $O/NAME.dtr)
trace() {
  rm -f $O/$2.fifo; mkfifo $O/$2.fifo
  grep -a '^D ' < $O/$2.fifo > $O/$2.dumps &
  KOF_EMULATOR=$EMU ARES_CPROF=$O/$2.fifo ARES_CPROF_EVERY=200 \
    python3 tools/test_kof98_ares.py --rom $O/$1.z64 --display $D --timeout $5 > $O/$2.prof.txt 2>&1 || true
  wait; rm -f $O/$2.fifo
  cp build/ares-kof98/ares.log $O/$2.prof.log
  ms=$(python3 tools/icache_layout.py window $O/$2.prof.log $O/$2.dumps $3 $4)
  echo "$2: frames $(($3 + 1))-$4 at $ms emulated ms"
  if [ -n "$6" ]; then export ARES_CPROF_DTRACE=$O/$2.dtr; else unset ARES_CPROF_DTRACE; fi
  KOF_EMULATOR=$EMU ARES_CPROF=/dev/null ARES_CPROF_EVERY=100000 ARES_CPROF_ITRACE=$O/$2.itr ARES_CPROF_ITRACE_MS=$ms \
    python3 tools/test_kof98_ares.py --rom $O/$1.z64 --display $D --timeout $5 > $O/$2.itr.txt 2>&1 || true
  grep -a 'CPROF itrace done\|CPROF dtrace done' build/ares-kof98/ares.log
}
# 1. .text: instruction traces of the builds without a layout (the result depends on the code only), moved to the
#    release build; the data at offset 0
#    (KOF_LAYOUT_FROM=2: from 2, with the builds and traces of an earlier run of 1)
[ "$KOF_LAYOUT_FROM" = 2 ] || { build bench bench NAT_LAYOUT=; build replay replay NAT_LAYOUT=; build release release NAT_LAYOUT=; }
itr=; dtr=; sums=
for w in $WINDOWS; do
  IFS=: read k f0 f1 to <<E
$w
E
  [ "$KOF_LAYOUT_FROM" = 2 ] || trace $k ${k}_$f1 $f0 $f1 $to
  python3 tools/icache_layout.py move $O/$k.map $O/release.map $O/${k}_$f1.itr $O/${k}_${f1}_r.itr
  itr="$itr $O/${k}_${f1}_r.itr"; sums="$sums $O/${k}_$f1.itr"
done
python3 tools/icache_layout.py place $O/release.map build/native/hot_layout.ld $itr --variants $O/bench.map $O/replay.map
# 2. the data: data traces of the builds with that .text, the offsets of .rodata and .data for the D-cache
build dbench bench; build dreplay replay
for w in $WINDOWS; do
  IFS=: read k f0 f1 to <<E
$w
E
  trace d$k d${k}_$f1 $f0 $f1 $to 1
  dtr="$dtr $O/d$k.map:$O/d${k}_$f1.dtr"; sums="$sums $O/d${k}_$f1.dtr"
done
off=$(python3 tools/icache_layout.py doff $dtr)
python3 tools/icache_layout.py place $O/release.map build/native/hot_layout.ld $itr --variants $O/bench.map $O/replay.map $off
# the three builds with the layout: the same .text, the same data mod 8 KB
build fbench bench; build freplay replay; build frelease release
python3 tools/icache_layout.py same build/native/hot_layout.ld $O/frelease.map $O/freplay.map $O/fbench.map
for f in $O/d*.itr; do echo "$f (the layout's .text): $($O/ic sim $f)"; done
grep -a 'KOF MEM pages' $O/dreplay_*.prof.log | head -1
rm -f build/kof98-native.elf kof98-native.z64 $O/*.z64 $O/*_r.itr $O/d*.itr
md5sum build/native/hot_layout.ld $sums   # into the Makefile's NAT_PROFILE_MD5
