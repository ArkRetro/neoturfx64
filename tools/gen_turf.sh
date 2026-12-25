#!/bin/sh
# turfmast's native code without time (docs/TURFMAST_NATIVO.md): build/p1/turfmast_native.c, every function resident, no
# interpreter behind it. The indirect targets are the ROM's (tools/code_pointers.py) and the coverage runs' of MAME
# (build/cov/*/pcs.jsonl, tools/cov_trace.sh), whose targets the ROM's list has to have.
set -e
cd "$(dirname "$0")/.."; mkdir -p build/p1
T=$(ls build/cov/*/pcs.jsonl)
python3 tools/code_pointers.py build/p1/turfmast_ptr.jsonl $T > build/p1/turfmast_ptr.txt; sed 's/ missing \[.*\]//; s/; tables {.*//' build/p1/turfmast_ptr.txt
# SEEDS="--seeds 5c4": only for the measurement windows (P1_STATE): the return of the object loop's JSR (A0) (0x5C2), where a
# state saved in the wait goes on; not in the cartridge: that loop would then be two functions that call each other
GAME=turfmast NATIVE_MAXSPAN=160 NATIVE_NOTIME=1 python3 tools/native68k.py --game turfmast $SEEDS --trace $T build/p1/turfmast_ptr.jsonl \
  --out build/p1/turfmast_native.c
