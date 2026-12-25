#!/bin/sh
# tools/gen_native.sh: the native kof98 code (docs/PLAN_NATIVO.md, docs/CPU.md 10), the one command that makes it:
# tools/native68k.py on every trace below, into build/native/ (kof98_native.c: every function resident, for the host
# check tools/check_native.sh and the bench cartridge; ovl/: main.c with the resident functions and a stub per cold
# one, ovl_NNN.c groups, groups.txt, for kof98-native.z64). Output is ROM-derived: never in git.
#   tools/gen_native.sh          (with build/native/hot.txt as it is)
#   HOT=1 tools/gen_native.sh    (also the hot list and the overlay profile build/native/ovl_prof.txt again:
#                                 tools/native_hot.sh on the code just made, then again)
# Needs build/prog/p68k.bin, build/rom/sp-s2.sp1, build/recomp/m68k_irqpoints.py (tools/check_chain.sh) and the
# traces in build/cap (tools/trace_coverage.py format; tr_cov_vsall1/2 are lane C's N5 coverage runs and tr_cov_arc9
# its full arcade run with random controls, BIOS test mode included, copied from its build/cap). Window and group
# sizes: native68k.py's defaults (--ovl-bytes 16000, --ovl-windows 32; OVL_WINDOWS=N for N windows). The overlay groups and windows follow
# build/native/ovl_prof.txt (tools/native_hot.sh: the captures, the attract and lane C's random-control runs
# build/cov/arc1, build/cov/vsall, build/cov/arc9, build/cov/attr, build/cov/arcj, build/cov/arck2 and build/cov/vs10,
# their inputs.txt and last.txt copied from lane C's build/cov), and the functions of any interrupt of it past the boot with more than OVL_SPIKE
# (16) loads are resident (with tr_cov_arc9 and build/cov/arc9, 12 made 1.24 MB of C resident, 2.26 MB of MIPS text,
# and 15 left 2.04 MB; with attr and arcj too, 15 leaves 2.08 MB, 16 2.03 MB with at most 15 loads in an interrupt
# of the profile past the boot, 17 none).
# Another game (GAME, default pulstar; tools/check_native.sh's): its traces build/trace/*.jsonl (the Makefile's
# GAME_TRACES), no seeds, the code in build/native/$GAME_native.c, the overlays in build/native/ovl as kof98's, the hot
# list and the profile from its captures (tools/native_hot.sh).
set -e
G=${GAME:-turfmast}
if [ $G != kof98 ]; then
  # check points every 160 cycles at most where they make no flag live (native68k.py NATIVE_MAXSPAN; NATIVE_MAXSPAN=0:
  # only the loop heads and the returns): chain_game_s5's exact runs interpret 2.17M instructions instead of 3.73M
  export NATIVE_MAXSPAN=${NATIVE_MAXSPAN-160}
  # only in the functions of chain_game_s5's long waits (98 % of the instructions it saves there: c40e 316k, c39c 164k,
  # 1ef6 161k, 5a0c 143k, c560 102k, c174 54k), and 0x45da (tools/recomp/nat_hand_pulstar.h's check points); in all of
  # them the code grew by 52 KB of the sprite cache's memory. NATIVE_MAXSPAN_ONLY= : in all
  [ $G = pulstar ] && export NATIVE_MAXSPAN_ONLY=${NATIVE_MAXSPAN_ONLY-1EF6,45DA,5A0C,5A58,C174,C39C,C40E,C428,C560,C568}
  # every trace of the canonical list (tools/native_traces_$G.txt) must be there: without some, the code made covers
  # less (a worktree without 6 of pulstar's 22 made 1599 functions instead of 2107); NATIVE_TRACES_PARTIAL=1 goes on
  if [ -f tools/native_traces_$G.txt ]; then
    miss=; for c in $(grep -v '^#' tools/native_traces_$G.txt); do [ -s build/trace/$c.jsonl ] || miss="$miss $c"; done
    if [ -n "$miss" ]; then
      echo "gen_native.sh: missing traces in build/trace (tools/native_traces_$G.txt):$miss" >&2
      [ "$NATIVE_TRACES_PARTIAL" = 1 ] || { echo "gen_native.sh: make them (tools/check_native.sh NATIVE_TRACE=build/trace) or NATIVE_TRACES_PARTIAL=1" >&2; exit 1; }
    fi
  fi
  make -s build/recomp/m68k_irqpoints.py build/recomp/irqpoints.c
  gen() { P=; [ -f build/native/ovl_prof.txt ] && P="--ovl-profile build/native/ovl_prof.txt --ovl-spike ${OVL_SPIKE:-16} --ovl-place build/native/ovl_place.txt"
    python3 tools/native68k.py --game $G --trace $(ls build/trace/*.jsonl) --out build/native/${G}_native.c --hot build/native/hot.txt \
    --ovl-dir build/native/ovl --ovl-bytes 16000 --ovl-windows ${OVL_WINDOWS:-32} $P \
    $([ -f build/native/${G}_romsites.txt ] && echo --rom-sites build/native/${G}_romsites.txt); }
  if [ -n "$HOT" ] || [ ! -f build/native/hot.txt ]; then
    [ -f build/native/hot.txt ] || : > build/native/hot.txt
    gen
    GAME=$G tools/native_hot.sh
  fi
  gen
  exit 0
fi
T=build/cap
TRACES="$T/tr_play/pcs.jsonl $T/tr_play2/pcs.jsonl $T/tr_live14000/pcs.jsonl $T/tr_kyo_iori/pcs.jsonl
  $T/tr_attract/pcs.jsonl $T/tr_combat/pcs.jsonl $T/tr_cov_vsall1/pcs.jsonl $T/tr_cov_vsall2/pcs.jsonl
  $T/tr_cov_arc9/pcs.jsonl $T/tr_cov_attr/pcs.jsonl $T/tr_cov_arcj/pcs.jsonl $T/tr_cov_arc9end/pcs.jsonl
  $T/tr_cov_arcjend/pcs.jsonl $T/tr_cov_arck2/pcs.jsonl $T/tr_cov_vs10/pcs.jsonl $T/tr_cov_vs2p/pcs.jsonl
  $T/tr_cov_vs2p_fp/pcs.jsonl"
make -s build/recomp/m68k_irqpoints.py build/recomp/irqpoints.c   # (the Makefile stops unless they are MAME 0.264's, IRQPOINTS_MD5)
for f in $TRACES; do [ -f $f ] || { echo "gen_native.sh: no $f"; exit 1; }; done
# function starts no trace has (native68k.py --seeds): its default a3da,a494, and 0x91c4e and 0x91d94, which chain_play's
# replay on the host (tools/check_native.sh, equal frame by frame with that MAME 0.264 capture) ran in the
# interpreter outside any function (its exact runs outside the native functions)
SEEDS=a3da,a494,91c4e,91d94
gen() { P=; [ -f build/native/ovl_prof.txt ] && P="--ovl-profile build/native/ovl_prof.txt --ovl-spike ${OVL_SPIKE:-16}"
  python3 tools/native68k.py --trace $TRACES --seeds $SEEDS --out build/native/kof98_native.c --hot build/native/hot.txt \
  --ovl-dir build/native/ovl --ovl-bytes 16000 --ovl-windows ${OVL_WINDOWS:-32} $P \
    $([ -f build/native/${G}_romsites.txt ] && echo --rom-sites build/native/${G}_romsites.txt); }
if [ -n "$HOT" ] || [ ! -f build/native/hot.txt ]; then
  [ -f build/native/hot.txt ] || : > build/native/hot.txt
  gen
  tools/native_hot.sh
fi
gen
