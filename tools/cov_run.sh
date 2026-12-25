#!/bin/sh
# tools/cov_run.sh DIR SCENARIO [END_FRAME]: runs a coverage scenario (tools/mame/cov_drive.lua, cov_scen.lua) in
# MAME 0.264 from power-on with no debugger, a fresh nvram and the fixed power-on date of tools/mame/fixtime.c;
# writes DIR/inputs.txt (the recorded input script, replayed by tools/cov_trace.sh / capture_chain.lua) and
# DIR/drive.log (its KOF COV lines and the closing RAM checksum). SNAP=1 keeps the scenario's snapshots in DIR/snap.
# KOF_BIOS: the MAME BIOS (default euro; e.g. unibios40 for the console mode), kept in DIR/bios for the replays.
# KOF_DSW: the board DIP switches as the DSW port byte in hex (default ff, all off; bf: SW:7 Free Play on), kept
# in DIR/dsw for the replays (tools/cov_trace.sh, cov_host.sh) and set through MAME's cfg/kof98.cfg.
# KOF_SAVERAM: a MAME nvram saveram file (the backup RAM, word-swapped) to power on with instead of a fresh one,
# kept as DIR/saveram0 for the replays (e.g. the soft DIPs of slot 1 at 0xD00226).
set -e
# KOF_GAME: the MAME system (default kof98; e.g. pulstar), its cfg/$KOF_GAME.cfg
G=${KOF_GAME:-kof98}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
D=$(realpath -m "$1"); SC=$2; END=${3:-200000}
mkdir -p "$D"; cd "$D"; rm -rf cfg nvram
B=${KOF_BIOS:-euro}; if [ "$B" = euro ]; then rm -f bios; else echo "$B" > bios; fi
dsw_cfg() {   # $1: the DSW port value (hex): MAME's cfg/kof98.cfg with those DIP switches (tools/cov_run.sh KOF_DSW)
  mkdir -p cfg; v=$((0x$1)); m=0; o=
  for b in 0 1 2 3 4 5 6 7; do
    [ $(( (v >> b) & 1 )) -eq 0 ] && o="$o            <port tag=\":DSW\" type=\"DIPSWITCH\" mask=\"$((1 << b))\" defvalue=\"$((1 << b))\" value=\"0\" />
"
  done
  printf '<?xml version="1.0"?>\n<mameconfig version="10">\n    <system name="'"$G"'">\n        <input>\n%s        </input>\n    </system>\n</mameconfig>\n' "$o" > cfg/$G.cfg
}
W=${KOF_DSW:-ff}; if [ "$W" = ff ]; then rm -f dsw; else echo "$W" > dsw; dsw_cfg "$W"; fi
rm -f saveram0; if [ -n "$KOF_SAVERAM" ]; then cp "$KOF_SAVERAM" saveram0; mkdir -p nvram/$G; cp saveram0 nvram/$G/saveram; fi
[ -f "$ROOT/build/fixtime.so" ] || cc -shared -fPIC -O2 -o "$ROOT/build/fixtime.so" "$ROOT/tools/mame/fixtime.c"
[ -n "$SNAP" ] && { rm -rf snap; mkdir -p snap; export KOF_SNAP_DIR=$D/snap; }
LD_PRELOAD=$ROOT/build/fixtime.so KOF_EPOCH=${KOF_EPOCH:-1796539434} KOF_SCENARIO=$SC KOF_RECORD=$D/inputs.txt \
KOF_END_FRAME=$END "${KOF_MAME:-/usr/games/mame}" "$G" -rompath "${KOF_ROM_DIR:-/home/user/roms}" -bios "$B" \
  -video none -sound none -skip_gameinfo -nothrottle -autoboot_delay 0 -autoboot_script "$ROOT/tools/mame/cov_drive.lua" \
  -cfg_directory cfg -nvram_directory nvram -state_directory "$D/sta" -snapshot_directory "$D/snap" > drive.log 2>&1
grep -a "KOF COV" drive.log | tail -3
