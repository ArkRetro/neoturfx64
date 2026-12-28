#!/bin/sh
# src/colour.c on the PC against a direct reference: random palettes, flashes, writes during the picture; each picture's tables are
# read (as the RSP does) only after the next picture's colour_prepare. run.sh [SETS]: 2 (the cartridge's) no picture wrong; 1: thousands
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d); sed '/__asm__ volatile("cache/d' src/colour.c > $T/colour.c
gcc -O2 -w -Itools/colour_fuzz -Isrc -o $T/f tools/colour_fuzz/colour_fuzz.c $T/colour.c || exit 1
r=0; for s in 1 2 3 4; do $T/f $s 6000 ${1:-2} > $T/$s & eval p$s=$!; done
for s in 1 2 3 4; do eval wait \$p$s || r=1; tail -1 $T/$s; done
rm -r "$T"; exit $r
