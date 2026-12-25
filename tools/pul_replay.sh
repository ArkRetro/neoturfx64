#!/bin/sh
# tools/pul_replay.sh INPUTS FRAMES: replays INPUTS (a tools/pul_search.sh inputs.txt) from power-on in MAME 0.264
# without the debugger and without save states, in the search's conditions (pulstar, euro BIOS, DSW 0xbf, fresh
# nvram, fixed power-on date), and prints tools/mame/cov_sum.lua's "KOF SUM frame ramsum" at each frame of FRAMES
# (comma list); PUL_SAVERAM as tools/pul_search.sh; working in PUL_REPLAY_DIR (default build/cov/replay): the search's "PUL END ramsum" must come out the same.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IN=$(realpath "$1")
[ -n "$PUL_SAVERAM" ] && PUL_SAVERAM=$(realpath "$PUL_SAVERAM")
D=${PUL_REPLAY_DIR:-$ROOT/build/cov/replay}; mkdir -p "$D"; cd "$D"; rm -rf cfg nvram; mkdir -p cfg
[ -n "$PUL_SAVERAM" ] && { mkdir -p nvram/pulstar; cp "$PUL_SAVERAM" nvram/pulstar/saveram; }
printf '<?xml version="1.0"?>\n<mameconfig version="10">\n    <system name="pulstar">\n        <input>\n            <port tag=":DSW" type="DIPSWITCH" mask="64" defvalue="64" value="0" />\n        </input>\n    </system>\n</mameconfig>\n' > cfg/pulstar.cfg
[ -f "$ROOT/build/fixtime.so" ] || cc -shared -fPIC -O2 -o "$ROOT/build/fixtime.so" "$ROOT/tools/mame/fixtime.c"
LD_PRELOAD=$ROOT/build/fixtime.so KOF_EPOCH=${KOF_EPOCH:-1796539434} KOF_INPUTS=$IN KOF_SUM_FRAMES=$2 \
  "${KOF_MAME:-/usr/games/mame}" pulstar -rompath "${KOF_ROM_DIR:-/home/user/roms}" -bios euro -video none -sound none \
  -noreadconfig -skip_gameinfo -nothrottle -autoboot_delay 0 -autoboot_script "$ROOT/tools/mame/cov_sum.lua" \
  -cfg_directory cfg -nvram_directory nvram 2>&1 | grep -a "^KOF SUM"
