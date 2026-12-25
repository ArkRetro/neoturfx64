#!/bin/sh
# tools/p1host.sh: P1's host programs (docs/P1_SIN_MAQUINA.md) from the tree's sources: build/p1/p1host
# (tools/recomp/p1host.c: P1 from an exact run's state, with its controls) and build/p1/p1boot (tools/recomp/p1boot.c:
# from power-on), on src/native/p1hw.c and build/p1/$GAME_native.c (the code without time: tools/gen_p1.sh, pulstar;
# tools/gen_turf.sh, turfmast). N=0: keep build/p1/o/$GAME.o (the native code unchanged). GAME: pulstar by default.
# turfmast: no 68000 interpreter behind the native code (NAT_NOINTERP), as in its cartridge.
set -e
G=${GAME:-pulstar}
CF="-O1 -w -DM68K_BUS32 -DGAME_$(echo $G | tr a-z A-Z) -I src -I tools/recomp -I build"; NF=
[ "$G" = turfmast ] && NF=-DNAT_NOINTERP
O=build/p1/o; mkdir -p $O
[ "$N" = 0 ] && [ -f $O/$G.o ] || nice cc $CF -DNATIVE -DNAT_NOTIME $NF -c build/p1/${G}_native.c -o $O/$G.o
cc $CF -c src/native/p1hw.c -o $O/p1hw.o
cc $CF -c src/neo/upd4990a.c -o $O/upd.o
cc $CF -c src/audio/snd_proto.c -o $O/sndp.o
cc $CF -c src/lspc.c -o $O/lspc.o
L="$O/p1hw.o $O/upd.o $O/sndp.o $O/lspc.o $O/$G.o -lm"
cc $CF -o build/p1/p1boot tools/recomp/p1boot.c $L
cc $CF -o build/p1/p1host tools/recomp/p1host.c $L
