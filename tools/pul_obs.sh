#!/bin/sh
# obs.sh OUTDIR "PLAN": observation from st140000 (development only)
ROOT=$(cd "$(dirname "$0")/.." && pwd)
D=$(realpath -m "$1"); mkdir -p "$D"; cd "$D"; rm -rf cfg nvram sta; mkdir -p cfg
cp $ROOT/build/cov/game/mk140000/cfg/pulstar.cfg cfg/
LD_PRELOAD=$ROOT/build/fixtime.so KOF_EPOCH=1796539434 OBS_STATE=${OBS_STATE:-$ROOT/build/cov/game/st140000.sta} OBS_F0=${OBS_F0:-140001} OBS_PLAN="$2" OBS_GAP=$OBS_GAP OBS_YMAX=$OBS_YMAX OBS_SAVE=$OBS_SAVE OBS_SUMS=$OBS_SUMS OBS_SNAP=$OBS_SNAP OBS_WATCH="$OBS_WATCH" OBS_WP=$OBS_WP OBS_REC=$D/rec.txt OBS_PREFIX=${OBS_PREFIX:-$ROOT/build/cov/game/pre6_140000_t15.txt} \
 /usr/games/mame pulstar -rompath /home/user/roms -bios euro -video none -sound none -noreadconfig ${OBS_DEBUG:+-debug -debugger none} -skip_gameinfo -nothrottle \
 -autoboot_delay 0 -autoboot_script $ROOT/tools/mame/pul_obs.lua -cfg_directory cfg -nvram_directory nvram -state_directory "$D/sta" -snapshot_directory "$D/snap" > obs.log 2>&1
[ -n "$OBS_SAVE" ] && cp sta/pulstar/obs_save.sta "$D/save.sta"; rm -rf sta
