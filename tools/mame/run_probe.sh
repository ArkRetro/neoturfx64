#!/bin/sh
# tools/mame/run_probe.sh DIR [SAVERAM]: a probe script (KOF_PROBE_SCRIPT in tools/mame: probe_mem.lua by default,
# probe_inputs.lua, probe_latch.lua, probe_ym.lua) in MAME 0.264 ($GAME, default pulstar; BIOS euro)
# with a fresh home in DIR (never another run's nvram, docs/PLAN.md §4), the fixed power-on date of
# tools/mame/fixtime.c, KOF_DSW (the DSW port byte, default bf: Free Play) through DIR/cfg/$GAME.cfg and, with
# SAVERAM, that nvram saveram (word-swapped, as MAME writes it) as the backup RAM at power-on. On exit MAME writes
# DIR/nvram/$GAME/saveram. The probe's variables (KOF_PROBE_AT, KOF_PROBE_RANGES, KOF_INPUTS...) pass through.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
G=${GAME:-turfmast}; D=$(realpath -m "$1")
rm -rf "$D/cfg" "$D/nvram"; mkdir -p "$D/cfg" "$D/nvram/$G"
v=$((0x${KOF_DSW:-bf})); o=
for b in 0 1 2 3 4 5 6 7; do
  [ $(( (v >> b) & 1 )) -eq 0 ] && o="$o    <port tag=\":DSW\" type=\"DIPSWITCH\" mask=\"$((1 << b))\" defvalue=\"$((1 << b))\" value=\"0\" />
"
done
printf '<?xml version="1.0"?>\n<mameconfig version="10">\n <system name="%s">\n  <input>\n%s  </input>\n </system>\n</mameconfig>\n' "$G" "$o" > "$D/cfg/$G.cfg"
[ -n "$2" ] && cp "$2" "$D/nvram/$G/saveram"
[ -f "$ROOT/build/fixtime.so" ] || cc -shared -fPIC -O2 -o "$ROOT/build/fixtime.so" "$ROOT/tools/mame/fixtime.c"
cd "$D"
LD_PRELOAD=$ROOT/build/fixtime.so KOF_EPOCH=${KOF_EPOCH:-1796539434} KOF_PROBE_OUT=$D \
  /usr/games/mame "$G" -rompath "${KOF_ROM_DIR:-/home/user/roms}" -bios euro -video none -sound none -skip_gameinfo \
  -nothrottle -autoboot_delay 0 -autoboot_script "$ROOT/tools/mame/${KOF_PROBE_SCRIPT:-probe_mem.lua}" -cfg_directory cfg \
  -nvram_directory nvram -snapshot_directory "$D" $KOF_MAME_ARGS > "$D/mame.log" 2>&1
