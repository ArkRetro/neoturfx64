#!/bin/sh
# tools/pul_game_cap.sh NAME INPUTS FIRST END "WHAT": writes build/cap/NAME/run.sh, a window chain capture (tools/cap_chain.sh,
# KOF_FIRST=FIRST, to frame END) of the run of INPUTS (copied as build/cap/NAME/inputs.txt) in the conditions of
# tools/pul_search.sh (pulstar, euro BIOS, DSW 0xbf, fresh nvram unless PUL_SAVERAM, fixed power-on date), with the
# video of every 1000th frame and of FIRST and END-1, and runs it. WHAT goes into run.sh's comment.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
C=$ROOT/build/cap/$1; mkdir -p "$C"
cp "$2" "$C/inputs.txt"
[ -n "$PUL_SAVERAM" ] && cp "$PUL_SAVERAM" "$C/saveram0"
F=$3; E=$4
FR=$F; f=$(( (F / 1000 + 1) * 1000 )); while [ $f -lt $E ]; do FR="$FR,$f"; f=$((f + 1000)); done; FR="$FR,$((E - 1))"
{
  echo '#!/bin/sh'
  echo "# pulstar window chain capture (tools/pul_game_cap.sh, docs/PULSTAR_ROM.md 7): $5" | fold -s -w 116 | sed '2,$s/^/# /'
  echo "# Euro BIOS, DSW 0xbf (Free Play), fixed power-on date (tools/mame/fixtime.c). Compacted by tools/cap_chain.sh."
  echo 'cd "$(dirname "$0")"'
  echo 'export KOF_GAME=pulstar KOF_DSW=bf KOF_IRQ_PC=584 KOF_RTE_PC=5b6 KOF_EPOCH=1796539434'
  [ -n "$PUL_SAVERAM" ] && echo 'export KOF_SAVERAM=$PWD/saveram0'
  echo "export KOF_VIDIRQ_WINDOW=1 KOF_FIRST=$F KOF_COUNT=$((E - F + 200)) KOF_END_FRAME=$E KOF_TRACE= KOF_INPUTS=\$PWD/inputs.txt"
  echo "export KOF_CAPTURE_FRAMES=\${FRAMES:-$FR}"
  echo 'exec ../../../tools/cap_chain.sh "$PWD"'
} > "$C/run.sh"
chmod +x "$C/run.sh"
df -h "$ROOT" | tail -1
"$C/run.sh" > "$C.out" 2>&1
du -sh "$C"
