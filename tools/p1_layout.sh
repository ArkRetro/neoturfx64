#!/bin/sh
# tools/p1_layout.sh [WINDIR [OUT.ld]]: the order of the P1 cartridge's .text (Makefile P1_LAY_IN,
# build/native/pulstar_p1_layout.ld; ROM-derived, never in git), all of it from the ROM and MAME's captures in one order:
#  1. each phase's window (its start state and controls) in WINDIR (build/p1/win): NAME_w.st and NAME_w.in, made by
#     tools/p1_phase.sh and tools/p1_bench_win.sh from the capture when they are not there;
#  2. the measurement cartridge without an order (P1_NOLAY=1) on each window, and its executed I-cache lines in ares
#     (tools/p1_itrace.py; ARES_CPROF_EMU, DISPLAY_N). No earlier layout has a part in it. With P3_PACK (the sound's
#     pack) that cartridge plays music as the playable one: its mixer is in the traces (the same command, phase 2's, in every
#     window: the command is a constant of the code, and all the traces must be of one link);
#  3. the place of each section (tools/icache_layout.py place) with those traces and that link's map. The overlay windows
#     (src/native/p1_ovl.c, at a multiple of 16 KB) stay where they are and the placed code goes round them.
# Then P1_LAY_MD5 in the Makefile: the md5 it prints. KEEP=1 keeps the traces ($T, some 300 MB a window).
set -e
cd "$(dirname "$0")/.."; W=${1:-build/p1/win}; o=${2:-build/native/pulstar_p1_layout.ld}
T=${T:-/dev/shm/p1_layout}; D=${DISPLAY_N:-87}; mkdir -p "$W" "$T"
rm -f build/p1/p1_n64.o build/pulstar/kof_main_p1.o   # (make does not see P1_SND or P1_PLAY change)
W=$(cd "$W"; pwd)
# window, capture, times counted (phases 4 and 6: the heaviest), part of the window traced, the phase's start interrupt if not the capture's first
list='s1 chain_play_s1 1 0.2 0.5
s2 chain_game_s2 1 0.05 0.5
s3 chain_game_s3 1 0.2 0.5
s4 chain_game_s4 2 0.05 0.5
s5 chain_game_s5 1 0.05 0.5
s6a chain_game_s6a 2 0.05 0.5
s7 chain_game_s7 1 0.2 0.5
s8 chain_game_s8 1 0.2 0.5
s9 chain_game_s9 1 0.2 0.5
end chain_ending 1 0.2 0.5
play - 1 0.2 0.5'
# play: no capture, phase 1 as the cartridge plays it alone: from power-on (build/p1/p1boot, tools/p1host.sh), START at
# VBlank 2410 and nothing else pressed, VBlanks 4380 to 4530 (object types that no capture has: tools/static_jumps.py)
if [ ! -f "$W/play_w.st" ]; then
  [ -x build/p1/p1boot ] || sh tools/p1host.sh
  printf '2410 :edge:joy:START 1 Player Start 1\n2440 :edge:joy:START 1 Player Start 0\n' > "$W/play.inputs"
  P1_SAVE="4380:$W/play_w.st:$W/play_w.in" P1_DSW=bf ./build/p1/p1boot build/prog/p68k.bin build/rom/sp-s2.sp1 "$W/play.inputs" 4530
fi
echo "$list" | while read n c k f t at; do
  [ -f "$W/${n}_w.st" ] && [ -f "$W/${n}_w.in" ] && continue
  [ -d build/cap/$c ] || { echo "$n: no $W/${n}_w.st and no capture build/cap/$c"; exit 1; }
  AT=$at sh tools/p1_phase.sh $c "$W" $n < /dev/null; sh tools/p1_bench_win.sh $c "$W" $n < /dev/null
done
set --
for n in s1 s2 s3 s4 s5 s6a s7 s8 s9 end play; do
  l=$(echo "$list" | grep "^$n "); k=$(echo $l | cut -d' ' -f3); f=$(echo $l | cut -d' ' -f4); t=$(echo $l | cut -d' ' -f5)
  if [ ! -f "$T/$n.itr" ]; then
    rm -f build/pulstar/romfs-p1/p1in.bin; snd=
    [ -z "$P3_PACK" ] || snd="P1_SND=8C P3_PACK=$P3_PACK"
    make pulstar-p1.z64 P1_NOLAY=1 P1_STATE="$W/${n}_w.st" P1_IN="$W/${n}_w.in" KOF_FRAME_LOG=1 $snd > "$T/$n.make" 2>&1 || { tail -3 "$T/$n.make"; exit 1; }
    m=$(md5sum < build/pulstar-p1.map); [ -z "$m0" ] || [ "$m" = "$m0" ] || { echo "$n: another link map: the traces do not go together"; exit 1; }
    m0=$m; cp build/pulstar-p1.map "$T/map"; cp build/pulstar-p1.elf "$T/elf"
    python3 tools/p1_itrace.py pulstar-p1.z64 "$T/$n" $D $f $t
  fi
  set -- "$@" "$T/$n.itr"; [ $k = 1 ] || set -- "$@" "$T/$n.itr"
done
nm=${N64_INST:-/workspace/toolchains/package/opt/libdragon}/bin/mips64-elf-nm
w=0x$($nm "$T/elf" | awk '$3 == "nat_ovl_windows" {print $1}')
python3 tools/icache_layout.py place "$T/map" "$T/out.ld" "$@" --hot ${HOT:-4000} --depth 1024 --fixed-from $w \
  --last-obj '(kof_main[^/]*|diag|ai_clock|p1_n64|p3_sound|mixer_split)\.o$' \
  --together '(^|/)(rdp_lspc|lspc|lspc_win|spr_cache)\.o\(\.text\.0hot\)$' > "$T/place.log"
cp "$T/out.ld" "$o"
[ -n "$KEEP" ] || for n in s1 s2 s3 s4 s5 s6a s7 s8 s9 end play; do rm -f "$T/$n.itr"; done
echo "$o: md5 $(md5sum < "$o" | cut -d' ' -f1) (P1_LAY_MD5 in the Makefile)"
