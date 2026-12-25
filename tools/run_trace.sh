#!/bin/sh
# usage: tools/run_trace.sh OUT_DIR END_FRAME [INPUTS] [SNAP_EVERY]
# MAME 0.264 kof98 (euro BIOS) instruction trace -> OUT_DIR/pcs.jsonl
set -e
OUT=$(realpath -m "$1"); END=$2; IN=${3:+$(realpath "$3")}; SNAP=${4:-0}
ROOT=$(dirname "$(realpath "$0")")/..
mkdir -p "$OUT"; cd "$OUT"
[ -p trace.fifo ] || mkfifo trace.fifo
python3 "$ROOT/tools/trace_coverage.py" trace.fifo pcs.jsonl 2> cov.log &
KOF_TRACE_FILE=$OUT/trace.fifo KOF_END_FRAME=$END KOF_INPUTS=$IN KOF_SNAP_EVERY=$SNAP \
  "${KOF_MAME:-/usr/games/mame}" kof98 -rompath "${KOF_ROM_DIR:-/home/user/roms}" -bios euro -video none -sound none -skip_gameinfo -nothrottle \
 -debug -debugger none -debugscript "$ROOT/tools/mame/start.cmd" -autoboot_delay 0 \
 -autoboot_script "$ROOT/tools/mame/trace_pcs.lua" -snapshot_directory "$OUT/snap" \
 -cfg_directory cfg -nvram_directory nvram > mame.log 2>&1
wait
cat cov.log
