#!/bin/sh
# tools/pul_bench.sh REV [OUTDIR]: Pulstar's frame-time bench in ares (lane C). A replay cartridge of REV plays the
# whole game of the captures chain_game_s2..chain_ending (build/cap/chain_ending/inputs.txt, power-on to the end,
# DSW 0xbf, fresh backup RAM, as MAME 0.264) with KOF_FRAME_LOG=1 (a KOF FT line per frame) and KOF_REPLAY_HASH=1 (a
# hash of the work RAM every 600 frames, never in a measured frame), the table in the romfs (KOF_REPLAY_ROM=1), and
# pictures only in the windows (KOF_BENCH_DRAW, each window with 300 frames before it): ares reaches the far windows
# without drawing the rest. Only the pictures are skipped: the logic, the sound and the pads run as in every build.
# The windows (MAME frame numbers, KOF FT's): phase 1's common bench 6000-9000 and the heaviest 300 frames of each
# stage word and the 10 heaviest of the game by objects in use (tools/pul_maxload.sh on the same game,
# build/cov/maxfull/windows.txt). Then tools/pul_ftstats.py: per window mean, p50, p95, p99, worst (and its frame),
# frames over 16 896 us and the parts; OUTDIR/bench.csv and OUTDIR/bench.txt.
# The run goes in segments of at most PUL_SEG seconds (default 3000) chained by ares states of this cartridge
# (B's ares with tools/ares/state-save-load.patch, PUL_ARES; ARES_STATE_SAVE_RUNS every PUL_STATE_EVERY VI fields,
# default 12000, in state.sK.N; the two newest kept, PUL_KEEP_STATES=1 all of them, listed by frame in states.txt): a state only works for the cartridge that saved it. PUL_DISPLAY (default 94).
# Diagnostic runs: PUL_TREE (another tree, for other make flags), PUL_MAKE (extra make variables, e.g.
# KOF_SLOW_US=30000 KOF_PROF=a,b), PUL_DRAW, PUL_WIN and PUL_END.
# REV's tree: tools/pul_tree.sh in build/bench/SHA, with tools/bench/bench_draw.patch when REV lacks KOF_BENCH_DRAW.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd); REV=${1:?usage: tools/pul_bench.sh REV [OUTDIR]}
SHA=$(git -C "$ROOT" rev-parse --short=7 "$REV^{commit}"); T=${PUL_TREE:-$ROOT/build/bench/$SHA}; O=${2:-$ROOT/build/bench/out-$SHA}
REF=${PUL_REF:-/home/user/pul-b}; ARES=${PUL_ARES:-$REF/build/ares-rsp/emu}; SEG=${PUL_SEG:-3000}; DISP=${PUL_DISPLAY:-94}
END=${PUL_END:-192904}; EVERY=${PUL_STATE_EVERY:-12000}
WIN=${PUL_WIN:-"6000-9000:fase1_banco 15732-16031:w1 40691-40990:w3 54720-55019:w2 82690-82989:w4 83163-83462:w4b 105379-105678:w5
125896-126195:w6a 132196-132495:w6b 132496-132795:w6c 138700-138999:w6 157242-157541:w7 169400-169699:w8 192605-192904:w9"}
DRAW=${PUL_DRAW:-5700:9000:15432:16031:40391:40990:54420:55019:82390:83462:105079:105678:125596:126195:131896:132795:138400:138999:156942:157541:169100:169699:192305:192904}
mkdir -p "$O"
df -Pk "$ROOT" | awk 'NR==2 && $4 < 3*1048576 {print "pul_bench: under 3 GB free"; exit 1}'
[ -d "$T" ] || PUL_REF=$REF sh "$ROOT/tools/pul_tree.sh" "$SHA" "$T"
cd "$T"
grep -q KOF_BENCH_DRAW Makefile || git apply "$ROOT/tools/bench/bench_draw.patch"
make -j2 pulstar-native.z64 KOF_REPLAY=$REF/build/cap/chain_ending/inputs.txt KOF_REPLAY_ROM=1 KOF_FRAME_LOG=1 KOF_REPLAY_HASH=1 \
  KOF_BENCH_DRAW=$DRAW $PUL_MAKE > "$O/make.log" 2>&1
cp pulstar-native.z64 "$O/bench.z64"
B=$O/ares; mkdir -p "$B"; k=0; last=0
# the display, started here and left running if it is not up: a runner that starts it stops it when it ends,
# which would take the other ares runs on it down
DISPLAY=:$DISP xdotool getdisplaygeometry > /dev/null 2>&1 || { setsid Xvfb :$DISP -screen 0 1024x768x24 -ac -nolisten tcp > /dev/null 2>&1 & sleep 2; }
while [ "$last" -lt "$END" ]; do
  k=$((k + 1)); st=$(ls -t "$O"/state.* 2>/dev/null | head -1 || true)
  env ARES_STATE_SAVE=$O/state.s$k ARES_STATE_SAVE_RUNS=$(seq -s, $EVERY $EVERY 600000) ${st:+ARES_STATE_LOAD=$st} KOF_EMULATOR=$ARES \
    timeout $((SEG + 120)) python3 "$ROOT/tools/test_pulstar_ares.py" replay --rom "$O/bench.z64" --display $DISP --base "$B" --until $END \
    --timeout $SEG > "$O/seg$k.out" 2>&1 || true
  cp "$B/replay/ares.log" "$O/seg$k.log" 2>/dev/null || : > "$O/seg$k.log"
  n=$(grep -ao 'KOF FT [0-9]*' "$O/seg$k.log" | tail -1 | cut -d' ' -f3); last=${n:-0}
  echo "segment $k: to frame $last${st:+ (from $(basename $st))}"
  grep -aq 'KOF ERROR' "$O/seg$k.log" && { grep -a 'KOF ERROR' "$O/seg$k.log" | head -2; break; }
  [ "${PUL_KEEP_STATES:-}" = 1 ] || ls -t "$O"/state.* 2>/dev/null | tail -n +3 | xargs -r rm -f   # the two newest states
  [ "$k" -ge 8 ] && { echo "pul_bench: 8 segments"; break; }
done
# each state with the frame of the KOF FT line before its save (states.txt: a window's run starts from the newest one
# before it, PUL_KEEP_STATES=1 keeps them all)
for f in "$O"/seg*.log; do awk '/^KOF FT /{fr=$3} /ARES STATE save .* ok/{print fr, $4}' "$f"; done > "$O/states.txt"
grep -ah 'KOF REPLAY frame=' "$O"/seg*.log | sort -u -t= -k2,2n > "$O/hash.txt"
python3 "$ROOT/tools/pul_ftstats.py" --csv "$O/bench.csv" "$O"/seg*.log -- $WIN | tee "$O/bench.txt"
