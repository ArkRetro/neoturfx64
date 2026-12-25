#!/bin/sh
# The native code without time (docs/P1_SIN_MAQUINA.md) for the P1/P2 cartridge and its host checks: build/p1/pulstar_native.c
# and its overlays, build/p1/ovl, with their windows from build/p1/ovl_place.txt (made here when there is none).
#   tools/gen_p1.sh          the code
#   tools/gen_p1.sh place    the windows of the new groups too: after a change of the groups (functions added, removed or
#                            resident); the groups of ovl_place.txt stay in theirs (all again: without the file)
# The windows come from the order in which this same code needs its groups, over the phases' windows and whole captures
# (tools/p1_ovlseq.sh, on the host; an older grouping's orders left out the groups made of parts of old ones: two of
# them in one window were loaded again at every step of phase 3).
# P1_OVL_WINDOWS: 64 windows of 8 KB (the memory of the scheduler that this build does not run: Makefile's build/p1/nsched.o)
set -e
cd "$(dirname "$0")/.."; W=${P1_OVL_WINDOWS:-64}; P=build/p1/ovl_place.txt; mkdir -p build/p1
# the jump tables' targets that no capture has (an object type, a state): translated too, not left to the interpreter
python3 tools/static_jumps.py build/p1/static.jsonl $(ls build/trace/*.jsonl)
gen() {
  NATIVE_MAXSPAN=160 NATIVE_NOTIME=1 python3 tools/native68k.py --game pulstar --trace $(ls build/trace/*.jsonl) build/p1/static.jsonl \
    --out build/p1/pulstar_native.c --hot build/native/hot.txt --ovl-dir build/p1/ovl --ovl-bytes 16000 --ovl-windows $W \
    --ovl-profile build/native/ovl_prof.txt --ovl-spike 16 $([ -f "$P" ] && echo --ovl-place $P) \
    --rom-sites build/native/pulstar_romsites.txt
}
gen
if [ "$1" = place ] || [ ! -f $P ]; then
  rm -f build/p1/p1_n64.o build/pulstar/kof_main_p1.o   # (built for either cartridge: make does not see P1_PLAY change)
  : > build/p1/pre.txt   # (the old one names the old groups)
  make -s -j3 pulstar-p1.z64 P1_PLAY=1 P1_NOLAY=1 GAME_LAYOUT=   # its novl.bin: the groups' sizes
  rm -f build/p1/p1_n64.o build/pulstar/kof_main_p1.o
  T=$(mktemp -d); trap 'rm -r "$T"' EXIT
  sh tools/p1host.sh; sh tools/p1_ovlseq.sh "$T"
  python3 tools/ovl_place.py --groups build/p1/ovl/groups.txt --novl build/pulstar/romfs-p1/novl.bin --windows $W --out $P.new $([ -f "$P" ] && echo --keep $P) $T/*.bin; mv $P.new $P
  python3 tools/p1_preload.py use build/p1/ovl/groups.txt $T build/p1/pre.txt   # what each phase needs, for src/native/p1_ovl.c p1_pre_idle
  gen
fi
