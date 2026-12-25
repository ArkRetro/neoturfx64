#!/bin/sh
# usage: tools/run_trace_z80_pcs.sh OUT_DIR START_FRAME END_FRAME [INPUTS]
# MAME 0.264 $GAME (default kof98; euro BIOS) Z80 instruction trace from START_FRAME (after
# the boot's last switch to m1) to END_FRAME -> OUT_DIR/pcs_m1.txt
# (tools/z80_trace_pcs.py), optionally with an input script
# (tools/inputs_combat.py). KOF_DSW: the DSW byte (e.g. bf, Free Play).
set -e
OUT=$(realpath -m "$1"); START=$2; END=$3; IN=${4:+$(realpath "$4")}
ROOT=$(dirname "$(realpath "$0")")/..
rm -rf "$OUT"; mkdir -p "$OUT"; cd "$OUT"
if [ -n "$KOF_DSW" ]; then   # the DSW port byte (hex; bf: Free Play) through cfg/$GAME.cfg, as tools/mame/run_probe.sh
  G=${GAME:-kof98}; v=$((0x$KOF_DSW)); o=; mkdir -p cfg
  for b in 0 1 2 3 4 5 6 7; do
    [ $(( (v >> b) & 1 )) -eq 0 ] && o="$o    <port tag=\":DSW\" type=\"DIPSWITCH\" mask=\"$((1 << b))\" defvalue=\"$((1 << b))\" value=\"0\" />
"
  done
  printf '<?xml version="1.0"?>\n<mameconfig version="10">\n <system name="%s">\n  <input>\n%s  </input>\n </system>\n</mameconfig>\n' "$G" "$o" > "cfg/$G.cfg"
fi
mkfifo trace.fifo
python3 "$ROOT/tools/z80_trace_pcs.py" trace.fifo pcs_m1.txt 2> cov.log &
KOF_TRACE_FILE=$OUT/trace.fifo KOF_TRACE_CPU=audiocpu KOF_TRACE_START=$START KOF_END_FRAME=$END KOF_INPUTS=$IN \
  "${KOF_MAME:-/usr/games/mame}" "${GAME:-kof98}" -rompath "${KOF_ROM_DIR:-/home/user/roms}" -bios euro -video none -sound none -skip_gameinfo -nothrottle \
 -debug -debugger none -debugscript "$ROOT/tools/mame/start.cmd" -autoboot_delay 0 \
 -autoboot_script "$ROOT/tools/mame/trace_pcs.lua" \
 -cfg_directory cfg -nvram_directory nvram > mame.log 2>&1
wait
cat cov.log
grep 'KOF machine reset' mame.log || true
