#!/bin/sh
# The entry counts of the recompiled m1 (build/z80/gen/$G_z80.c) on the host, per Z80 PC, over the given
# captures (default chain_play_s1 chain_game_s3), into build/z80/$G_z80hot/CAP.txt. With that directory the
# Makefile builds snd_cpu.o from build/z80/hot/$G_z80.c (tools/z80_hot_order.py: the same blocks, those that
# run placed together for the I-cache). Each capture must still come out EQUAL BY FRAME.
set -e
G=${GAME:-turfmast}
[ $# -gt 0 ] || set -- chain_play_s1 chain_game_s3
D=build/z80/${G}_z80hot; mkdir -p $D
for c in "$@"; do
  Z80HC=$PWD/$D/$c.txt NATIVE_NSCHED=1 NATIVE_SND_CFLAGS="-include $PWD/tools/recomp/z80hc.h" tools/check_native.sh $c | tail -1
done
