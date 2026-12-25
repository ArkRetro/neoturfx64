#!/bin/sh
# tools/upd4990a_diff.sh [REF] [SEEDS] [STEPS]: src/neo/upd4990a.c against its version at git REF (default 47db95b,
# the one that fires TP one expiry at a time) with tools/upd4990a_diff.c, SEEDS seeds (default 8) of STEPS calls
# (default 2000000) each.
set -e
REF=${1:-47db95b}; SEEDS=${2:-8}; STEPS=${3:-2000000}
O=build/host/upd4990a_diff; mkdir -p $O
# each copy with an accessor for the state upd4990a.h does not show: the timers' and the global order numbers
# (seq: which of two timers with the same expiry fires first) and the time (now)
A='uint64_t upd4990a_dbg(int i) { return i < NTIMERS ? tm[i].seq : i == NTIMERS ? seq : i == NTIMERS + 1 ? now.s : now.a; }'
{ git show $REF:src/neo/upd4990a.c; echo "$A"; } > $O/old.c
{ cat src/neo/upd4990a.c; echo "$A"; } > $O/new.c
cp src/neo/upd4990a.h $O/upd4990a.h
R="-Dupd4990a_init=old_upd4990a_init -Dupd4990a_write=old_upd4990a_write -Dupd4990a_bits=old_upd4990a_bits -Dupd4990a_timer=old_upd4990a_timer -Dupd4990a_adjusts=old_upd4990a_adjusts -Dupd4990a_dbg=old_upd4990a_dbg"
cc -O2 -w $R -I $O -c $O/old.c -o $O/old.o
cc -O2 -Wall -I src/neo -c $O/new.c -o $O/new.o
cc -O2 -Wall -I src tools/upd4990a_diff.c $O/new.o $O/old.o -o $O/upd4990a_diff
fail=0
for s in $(seq 1 $SEEDS); do ./$O/upd4990a_diff $s $STEPS || fail=1; done
exit $fail
