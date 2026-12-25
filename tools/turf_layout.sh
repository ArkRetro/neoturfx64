#!/bin/sh
# tools/turf_layout.sh HOLE1.txt RANDOM.txt [OUT.ld]: the order of turfmast-p1.z64's .text (Makefile P1_LAY_IN,
# build/native/turfmast_p1_layout.ld; ROM-derived, never in git), from the game's own run alone:
#  1. the windows of 120 VBlanks of its scenes, saved by the native host (build/p1/p1boot, tools/p1host.sh) in games from
#     power-on: HOLE1.txt (chain_hole1's inputs by step, tools/turf_steps.py, and on to hole 2) and RANDOM.txt (random
#     presses: a putt); the VBlanks of `list' are those of these two games;
#  2. the measurement cartridge without an order on each window. Its native code has one entry more (tools/gen_turf.sh
#     SEEDS): a state saved in the wait goes on at the object loop's return. The state's stacked return, 0xD5A2 in the
#     middle of the wait loop, is put at the loop's start 0xD59C (a turn of the wait's counter, nothing else);
#  3. its executed I-cache lines in ares (tools/p1_itrace.py; ARES_CPROF_EMU, DISPLAY_N) and tools/icache_layout.py.
# KEEP_WIN=1: with the windows of build/p1/win as they are (the inputs are then not read: /dev/null twice)
set -e
H=$(realpath "$1"); R=$(realpath "$2"); cd "$(dirname "$0")/.."; o=${3:-build/native/turfmast_p1_layout.ld}
T=${T:-/dev/shm/turf_layout}; D=${DISPLAY_N:-84}; W=$PWD/build/p1/win; mkdir -p "$T" "$W" build/native
[ -x build/p1/p1boot ] || GAME=turfmast sh tools/p1host.sh
[ -f build/p1/turfmast_native.c ] || sh tools/gen_turf.sh
cp build/p1/turfmast_native.c "$T/product.c"; SEEDS='--seeds 5c4' sh tools/gen_turf.sh > /dev/null
cp build/p1/turfmast_native.c build/p1/native_med.c; cp "$T/product.c" build/p1/turfmast_native.c
rm -f build/p1/native_n64.o build/p1/p1_n64.o build/turfmast/kof_main_p1.o   # (make does not see P1_STATE or P1_PLAY change)
list="att 1000 $H
tit 1400 $H
sel 1700 $H
bola 2250 $H
vue 2600 $H
tee2 7100 $H
vue2 7400 $H
bun 8200 $H
pap 4340 $R
pho 4500 $R
pt2 5412 $R"
echo "$list" | while read v n f; do
  if [ -z "$KEEP_WIN" ]; then
  P1_SAVE="$n:$W/$v.st:$W/$v.in" P1_DSW=bf build/p1/p1boot build/prog/p68k.bin build/rom/sp-s2.sp1 "$f" $((n+120)) > /dev/null 2>&1
  python3 - "$W/$v.st" <<'P'
import struct,sys
b=bytearray(open(sys.argv[1],'rb').read()); assert b[:8]==b'P1STATE1'
sp=struct.unpack_from('<I',b,8+15*4)[0]; o=8+18*4+8+(sp&0xffff)+2   # p1hw.h p1_state_t: a7, then ram
if b[o:o+4]!=bytes.fromhex('0000d5a2'): sys.exit('%s: stacked return %s, not 0000d5a2'%(sys.argv[1],b[o:o+4].hex()))
b[o:o+4]=bytes.fromhex('0000d59c'); open(sys.argv[1],'wb').write(b)
P
  fi
  rm -f build/turfmast/romfs-p1/p1in.bin build/turfmast/romfs-p1/p1state.bin
  make turfmast-p1.z64 P1_NOLAY=1 P1_NATIVE_C=build/p1/native_med.c KOF_NO_SOUND=1 P1_STATE="$W/$v.st" P1_IN="$W/$v.in" KOF_FRAME_LOG=1 > "$T/make.log" 2>&1 < /dev/null || { tail -3 "$T/make.log"; exit 1; }
  [ ! -f "$T/map" ] || [ $v = att ] || cmp -s build/turfmast-p1.map "$T/map" || { echo "$v: another link map"; exit 1; }
  cp build/turfmast-p1.map "$T/map"
  python3 tools/p1_itrace.py turfmast-p1.z64 "$T/$v" $D 0.35 0.5 < /dev/null
done
python3 tools/icache_layout.py place "$T/map" "$T/out.ld" $(for v in tit tit bola tee2 pap pho pt2 vue att sel vue2 bun; do echo "$T/$v.itr"; done) --hot 4000 --depth 1024 \
  --last-obj '(kof_main[^/]*|diag|ai_clock|p1_n64|p3_sound|mixer_split)\.o$' \
  --together '(^|/)(rdp_lspc|lspc|lspc_win|spr_cache)\.o\(\.text\.0hot\)$' > "$T/place.log"
cp "$T/out.ld" "$o"; rm -f "$T"/*.itr build/p1/native_n64.o build/p1/p1_n64.o build/turfmast/kof_main_p1.o build/turfmast/romfs-p1/p1in.bin build/turfmast/romfs-p1/p1state.bin turfmast-p1.z64
echo "$o: md5 $(md5sum < "$o" | cut -d' ' -f1)"
