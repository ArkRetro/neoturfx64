#!/bin/sh
# tools/check_coin.sh [--quick]: p1boot and p1host from the current sources (build/p1/pulstar_native.c: Makefile, the P1
# cartridge's code), then tools/check_coin.py: coins (both slots, service) and START at many VBlanks from power-on
set -e
cd "$(dirname "$0")/.."
O=build/p1/coin; mkdir -p $O
CF="-O1 -w -DM68K_BUS32 -DGAME_PULSTAR -I src -I tools/recomp"
[ $O/native.o -nt build/p1/pulstar_native.c ] && [ $O/native.o -nt tools/recomp/native_rt.h ] && [ $O/native.o -nt tools/recomp/nat_hand.h ] ||
  cc $CF -DNATIVE -DNAT_NOTIME -c build/p1/pulstar_native.c -o $O/native.o
L="src/native/p1hw.c src/lspc.c src/neo/upd4990a.c src/audio/snd_proto.c $O/native.o -lm"
cc $CF -o $O/p1boot tools/recomp/p1boot.c $L
cc $CF -o $O/p1host tools/recomp/p1host.c $L
exec python3 tools/check_coin.py "$@" $O/p1boot
