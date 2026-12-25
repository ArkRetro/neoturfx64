#!/bin/sh
# CPU check (docs/CPU.md): rebuilds the program image and compares it with
# MAME's dump, regenerates the recompiled C and runs it against every MAME
# capture: registers, RAM, backup RAM and I/O must be identical.
# Captures (build/cap/, never in git) are made with tools/capture_frames.py:
#   boot002  2 280          power-on, BIOS, game reset, first game frames
#   boot292  292 60         after the game's reset
#   att536e  536 60         attract
#   att1000d 1000 60        attract
#   prot1730 1730 12 --inputs build/cap/combat_inputs.txt   protection check
#   cmb3000d 3000 60 --inputs build/cap/combat_inputs.txt   combat
set -e
cd "$(dirname "$0")/.."
python3 tools/kof98_program.py --check build/cap/dump1/region_f0.bin
TR="build/cap/tr_attract/pcs.jsonl build/cap/tr_combat/pcs.jsonl"
fail=0
for c in boot002 boot292 att536e att1000d prot1730 cmb3000d; do
  if python3 tools/recomp_bench.py build/cap/$c --trace $TR > build/cap/$c/bench.txt 2>&1; then r=ok; else r=FAIL; fail=1; fi
  echo "$c: $(tail -1 build/cap/$c/bench.txt) [$r]"
done
exit $fail
