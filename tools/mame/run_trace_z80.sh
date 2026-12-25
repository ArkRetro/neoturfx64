#!/bin/sh
# run_trace_z80.sh ROMPATH WORK FRAME FRAMES : trace_z80.lua (Z80 trace window).
# Fresh cfg/nvram every run, so the run is deterministic.
set -e
ROM=$(realpath "$1"); W=$(realpath -m "$2"); HERE=$(dirname "$(realpath "$0")")
rm -rf "$W"; mkdir -p "$W/cfg" "$W/nvram"
cd "$W"
if [ "$3" -lt 0 ]; then
  # power-on window: one more stop, at trace_z80.lua's Z80 breakpoint
  printf 'g\ng\n' > start.cmd
else
  printf 'g\n' > start.cmd
fi
KOF_CAPTURE_DIR="$W" KOF_TRACE_FRAME="$3" KOF_TRACE_FRAMES="$4" "${KOF_MAME:-/usr/games/mame}" kof98 \
  -rompath "$ROM" -bios euro -video none -sound none -skip_gameinfo -nothrottle \
  -debug -debugger none -debugscript start.cmd -autoboot_delay 0 \
  -autoboot_script "$HERE/trace_z80.lua" -cfg_directory cfg -nvram_directory nvram > mame.log 2>&1
if [ "$3" -lt 0 ]; then
  # the first instruction was traced before that stop, without its register
  # line: it is the power-on state of z80snap.txt at total cycle 0
  python3 - z80snap.txt z80trace.log <<'PY'
import sys
s = dict(l.split() for l in open(sys.argv[1]))
t = open(sys.argv[2]).read()
assert t.startswith('0000: '), 'power-on trace must start at 0000'
k = ['PC','SP','AF','BC','DE','HL','IX','IY','AF2','BC2','DE2','HL2','WZ','R','I','IM','IFF1','IFF2','HALT']
open(sys.argv[2], 'w').write(' '.join(s[x] for x in k) + ' 0\n' + t)
PY
fi
