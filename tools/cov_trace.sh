#!/bin/sh
# tools/cov_trace.sh DIR [END_FRAME]: replays DIR/inputs.txt (tools/cov_run.sh) in MAME 0.264 from power-on with the
# debugger's instruction trace (tools/mame/trace_pcs.lua, the date of tools/mame/fixtime.c, a fresh nvram) and keeps
# the coverage in DIR/pcs.jsonl (tools/cov_pcs.py: each PC in the first frame that runs it, plus the indirect
# jump targets), compressed to DIR/pcs.jsonl.xz when COV_XZ=1. END_FRAME defaults to the last frame of the
# recorded run (DIR/drive.log). docs/COVERAGE.md.
# With DIR/frames.txt (tools/cov_windows.py) only those frames are traced (tools/mame/cov_tracewin.lua, the FIFO
# reopened for each window), KOF_TRACE_MARGIN frames around each. The BIOS is DIR/bios (tools/cov_run.sh), else euro;
# the DIP switches DIR/dsw, else all off.
set -e
# KOF_GAME: the MAME system (default kof98; e.g. pulstar), its cfg/$KOF_GAME.cfg
G=${KOF_GAME:-kof98}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
D=$(realpath "$1")
END=${2:-$(sed -n 's/.*KOF COV END frame=\([0-9]*\).*/\1/p' "$D/drive.log" | tail -1)}
cd "$D"; rm -rf cfg nvram trace.fifo; mkfifo trace.fifo
B=$(cat bios 2>/dev/null || echo euro)
dsw_cfg() {   # $1: the DSW port value (hex): MAME's cfg/kof98.cfg with those DIP switches (tools/cov_run.sh KOF_DSW)
  mkdir -p cfg; v=$((0x$1)); m=0; o=
  for b in 0 1 2 3 4 5 6 7; do
    [ $(( (v >> b) & 1 )) -eq 0 ] && o="$o            <port tag=\":DSW\" type=\"DIPSWITCH\" mask=\"$((1 << b))\" defvalue=\"$((1 << b))\" value=\"0\" />
"
  done
  printf '<?xml version="1.0"?>\n<mameconfig version="10">\n    <system name="'"$G"'">\n        <input>\n%s        </input>\n    </system>\n</mameconfig>\n' "$o" > cfg/$G.cfg
}
[ -f dsw ] && dsw_cfg "$(cat dsw)"
# DIR/saveram0 (tools/cov_run.sh KOF_SAVERAM): the backup RAM to power on with
[ -f saveram0 ] && { mkdir -p nvram/$G; cp saveram0 nvram/$G/saveram; }
LUA=trace_pcs.lua; RO=
[ -f frames.txt ] && { LUA=cov_tracewin.lua; RO=--reopen; export KOF_TRACE_FRAMES=$D/frames.txt; }
python3 "$ROOT/tools/cov_pcs.py" trace.fifo pcs.jsonl $RO 2> cov.log &
LD_PRELOAD=$ROOT/build/fixtime.so KOF_EPOCH=${KOF_EPOCH:-1796539434} KOF_TRACE_FILE=$D/trace.fifo KOF_END_FRAME=$END \
KOF_INPUTS=$D/inputs.txt "${KOF_MAME:-/usr/games/mame}" "$G" -rompath "${KOF_ROM_DIR:-/home/user/roms}" -bios "$B" \
  -video none -sound none -skip_gameinfo -nothrottle -debug -debugger none -debugscript "$ROOT/tools/mame/start.cmd" \
  -autoboot_delay 0 -autoboot_script "$ROOT/tools/mame/$LUA" -cfg_directory cfg -nvram_directory nvram > mame.log 2>&1
wait
rm -f trace.fifo
cat cov.log
[ -n "$COV_XZ" ] && xz -f -T2 pcs.jsonl
exit 0
