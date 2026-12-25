#!/bin/sh
# tools/p1_ovlseq.sh OUTDIR [WINDIR]: the order in which the code without time needs its overlay groups (build/p1/ovl, the
# grouping of now), for tools/ovl_place.py: tools/recomp/p1boot.c with the groups linked in (native_rt.h NAT_OVL_HOST,
# P1_OVLSEQ), over each phase's window (WINDIR, build/p1/win: tools/p1_layout.sh) and its
# whole capture (NAME.st, NAME.in: tools/p1_phase.sh), and, from power-on, the captures' controls and the attract. Exact, unlike the orders of an older grouping (tools/ovl_seqmap.py), which cannot say when a
# group made of parts of old ones is needed. OUTDIR/w_NAME.bin, OUTDIR/f_NAME.bin (the whole capture), OUTDIR/c_NAME.bin; and beside each, .use (P1_USE): the
# phase at each step and the P ROM's pages read in it (tools/p1_preload.py). After tools/p1host.sh.
set -e
cd "$(dirname "$0")/.."; Q=$1; W=${2:-build/p1/win}; O=$(mktemp -d /dev/shm/p1ovlseq.XXXXXX); trap 'rm -r "$O"' EXIT; mkdir -p "$Q"
CF="-O1 -w -DM68K_BUS32 -DGAME_PULSTAR -DNAT_OVL_HOST -I src -I tools/recomp"
for f in build/p1/ovl/main.c build/p1/ovl/ovl_*.c; do b=${f##*/}; echo "nice cc $CF -DNATIVE -DNAT_NOTIME -I build/p1/ovl -c $f -o $O/${b%.c}.o"; done | xargs -P "${NATIVE_JOBS:-3}" -I{} sh -c {}
cc $CF -o "$O/p1boot" tools/recomp/p1boot.c build/p1/o/lspc.o build/p1/o/p1hw.o build/p1/o/upd.o build/p1/o/sndp.o "$O"/main.o "$O"/ovl_*.o -lm
R="build/prog/p68k.bin build/rom/sp-s2.sp1"; : > "$O/none"
for w in s1 s2 s3 s4 s5 s6a s7 s8 s9 end play; do   # (a window whose controls end first ends there)
  P1_OVLSEQ=$Q/w_$w.bin P1_USE=$Q/w_$w.use P1_STATE=$W/${w}_w.st P1_IN=$W/${w}_w.in "$O/p1boot" $R "$O/none" 300 > /dev/null 2>&1 || [ -s "$Q/w_$w.bin" ]
done
for w in s1 s2 s3 s4 s5 s6a s6b s7 s8 s9 end; do
  [ -f "$W/$w.st" ] && [ -f "$W/$w.in" ] || { echo "no $W/$w.st, .in: the phase only by its window"; continue; }
  P1_OVLSEQ=$Q/f_$w.bin P1_USE=$Q/f_$w.use P1_STATE=$W/$w.st P1_IN=$W/$w.in "$O/p1boot" $R "$O/none" 1000000 > /dev/null 2>&1 || [ -s "$Q/f_$w.bin" ]
done
run() { P1_DSW=bf P1_OVLSEQ=$Q/c_$1.bin P1_USE=$Q/c_$1.use nice "$O/p1boot" $R "$2" "$3" > /dev/null 2>&1; }
run attract "$O/none" 16000
run play "$W/play.inputs" 11000
for c in chain_play_s1 chain_2p chain_best chain_game_s3; do run ${c#chain_} build/cap/$c/inputs.txt 16000; done
ls "$Q"/*.bin | wc -l
