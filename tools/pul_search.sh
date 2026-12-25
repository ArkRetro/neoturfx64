#!/bin/sh
# tools/pul_search.sh DIR END [FREE]: tools/mame/pul_search.lua in MAME 0.264 (pulstar, euro BIOS, DSW 0xbf, fresh
# nvram, the fixed power-on date of tools/mame/fixtime.c); writes DIR/inputs.txt and DIR/search.log. PUL_SEED, PUL_SEG.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
[ -n "$PUL_PREFIX" ] && PUL_PREFIX=$(realpath "$PUL_PREFIX")
[ -n "$PUL_SAVERAM" ] && PUL_SAVERAM=$(realpath "$PUL_SAVERAM")
D=$(realpath -m "$1"); mkdir -p "$D"; cd "$D"; rm -rf cfg nvram sta
mkdir -p cfg
printf '<?xml version="1.0"?>\n<mameconfig version="10">\n    <system name="pulstar">\n        <input>\n            <port tag=":DSW" type="DIPSWITCH" mask="64" defvalue="64" value="0" />\n        </input>\n    </system>\n</mameconfig>\n' > cfg/pulstar.cfg
echo bf > dsw
# PUL_SAVERAM=FILE: a MAME nvram saveram (tools/cap_chain.sh KOF_SAVERAM) to power on with instead of a fresh one
[ -n "$PUL_SAVERAM" ] && { mkdir -p nvram/pulstar; cp "$PUL_SAVERAM" nvram/pulstar/saveram; }
[ -f "$ROOT/build/fixtime.so" ] || cc -shared -fPIC -O2 -o "$ROOT/build/fixtime.so" "$ROOT/tools/mame/fixtime.c"
[ -n "$SNAP" ] && { rm -rf snap; mkdir -p snap; export KOF_SNAP_DIR=$D/snap; }
LD_PRELOAD=$ROOT/build/fixtime.so KOF_EPOCH=${KOF_EPOCH:-1796539434} KOF_RECORD=$D/inputs.txt PUL_END=$2 PUL_FREE=${3:-$2} PUL_AFTER_CLEAR=$PUL_AFTER_CLEAR PUL_UNTIL=$PUL_UNTIL PUL_STAGE_DOWN=$PUL_STAGE_DOWN PUL_PREFIX=$PUL_PREFIX PUL_RESUME=$PUL_RESUME PUL_SEED=$PUL_SEED PUL_2P=$PUL_2P PUL_NOSTART=$PUL_NOSTART PUL_SCORE=$PUL_SCORE PUL_FIRE=$PUL_FIRE PUL_SEG=$PUL_SEG PUL_RING=$PUL_RING PUL_BOX=$PUL_BOX PUL_MAXDEPTH=$PUL_MAXDEPTH PUL_ACCEPT=$PUL_ACCEPT PUL_RECOVER=$PUL_RECOVER PUL_STUCK=$PUL_STUCK PUL_DANGER=$PUL_DANGER PUL_BOX_AT=$PUL_BOX_AT PUL_HITLOG=$PUL_HITLOG PUL_TERRAIN=$PUL_TERRAIN PUL_DANGER_UNTIL=$PUL_DANGER_UNTIL PUL_HP=$PUL_HP PUL_PROG=$PUL_PROG PUL_TRACK=$PUL_TRACK PUL_STATE=$PUL_STATE PUL_BOXP=$PUL_BOXP PUL_TRACK_VIA=$PUL_TRACK_VIA PUL_PREDCHECK=$PUL_PREDCHECK PUL_HITLOSS=$PUL_HITLOSS PUL_BACKMAX=$PUL_BACKMAX PUL_TRACK_VULN=$PUL_TRACK_VULN PUL_BOX_PIN=$PUL_BOX_PIN PUL_BACKLOADS=$PUL_BACKLOADS PUL_PLAN="$PUL_PLAN" PUL_TRACK_YMAX=$PUL_TRACK_YMAX PUL_UNTIL_WORD=$PUL_UNTIL_WORD PUL_UNTIL_BYTE=$PUL_UNTIL_BYTE PUL_FREE_IDLE=$PUL_FREE_IDLE \
  "${KOF_MAME:-/usr/games/mame}" pulstar -rompath "${KOF_ROM_DIR:-/home/user/roms}" -bios euro -video none -sound none -noreadconfig \
  -skip_gameinfo -nothrottle -autoboot_delay 0 -autoboot_script "$ROOT/tools/mame/pul_search.lua" \
  -cfg_directory cfg -nvram_directory nvram -state_directory "$D/sta" > search.log 2>&1
[ -n "$PUL_KEEPSTATES" ] || rm -rf sta
grep -a "^PUL" search.log | tail -3
