#!/bin/sh
# tools/p1host.sh: P1's host programs (docs/P1_SIN_MAQUINA.md) from the tree's sources: build/p1/p1host
# (tools/recomp/p1host.c: P1 from an exact run's state, with its controls) and build/p1/p1boot (tools/recomp/p1boot.c:
# from power-on), on src/native/p1hw.c and build/p1/pulstar_native.c (the code without time, made by the P1 cartridge's
# rule: tools/native68k.py NATIVE_NOTIME=1). N=0: keep build/p1/o/native.o (the native code unchanged).
set -e
CF="-O1 -w -DM68K_BUS32 -DGAME_PULSTAR -I src -I tools/recomp"
O=build/p1/o; mkdir -p $O
[ "$N" = 0 ] && [ -f $O/native.o ] || nice cc $CF -DNATIVE -DNAT_NOTIME -c build/p1/pulstar_native.c -o $O/native.o
cc $CF -c src/native/p1hw.c -o $O/p1hw.o
cc $CF -c src/neo/upd4990a.c -o $O/upd.o
cc $CF -c src/audio/snd_proto.c -o $O/sndp.o
cc $CF -c src/lspc.c -o $O/lspc.o
L="$O/p1hw.o $O/upd.o $O/sndp.o $O/lspc.o $O/native.o -lm"
cc $CF -o build/p1/p1boot tools/recomp/p1boot.c $L
cc $CF -o build/p1/p1host tools/recomp/p1host.c $L
