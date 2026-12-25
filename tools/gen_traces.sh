#!/bin/sh
# tools/gen_traces.sh [CAPTURE...]: the traces of the native code (docs/CPU.md, "Trazas") into build/trace, one
# tools/check_native.sh run with NATIVE_TRACE per capture of tools/native_traces_$GAME.txt (or the ones given). Each
# run compares every frame with MAME's capture: a capture whose run is not EQUAL BY FRAME stops the script, and its
# trace is not kept. Then tools/gen_native.sh (HOT=1 for the hot list and the overlay profile again).
set -e
G=${GAME:-turfmast}
caps=${*:-$(grep -v '^#' tools/native_traces_$G.txt)}
T=build/trace.tmp; mkdir -p $T build/trace
for c in $caps; do
  rm -f $T/$c.jsonl $T/$c.counts
  NATIVE_TRACE=$T GAME=$G tools/check_native.sh $c > $T/$c.log 2>&1 || { echo "$c: check_native failed ($T/$c.log)"; exit 1; }
  grep -q "^$c: EQUAL BY FRAME" $T/$c.log || { echo "$c: not EQUAL BY FRAME ($T/$c.log)"; exit 1; }
  mv $T/$c.jsonl $T/$c.counts build/trace/
  echo "$c: EQUAL BY FRAME, trace in build/trace/$c.jsonl"
done
