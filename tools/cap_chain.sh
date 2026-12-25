#!/bin/sh
# tools/cap_chain.sh DIR: a chain capture in MAME 0.264 (tools/mame/capture_chain_vidirq.lua: capture_chain.lua's
# registers, RAM, backup RAM, bank and vectors at every IRQ1 entry plus the I/O log, capture_video.lua's frames of
# KOF_CAPTURE_FRAMES and the video state at every IRQ1), kept small while MAME writes it:
#   debug.log  -> debug.log.xz   (tools/cap_compact.py stream: copied into xz as it grows, punched out behind)
#   vidirq.bin -> vidirq.bin.xz  (the same)
#   frame_*.bin -> frames_video.tar.xz (at the end)
#   e{n}_*.bin -> e_chunks/e{k}.tar.xz, blocks of 500 interrupts (tools/cap_compact.py pack; unpack gives the files
#                 back bit for bit)
# The settings come from the environment, which DIR/run.sh sets (so that the capture is made again by running it):
#   KOF_GAME (default kof98)  KOF_FIRST  KOF_COUNT  KOF_END_FRAME  KOF_INPUTS  KOF_CAPTURE_FRAMES
#   KOF_IRQ_PC / KOF_RTE_PC (the cartridge's IRQ1 handler and its RTE, tools/mame/capture_chain.lua)
#   KOF_DSW: the DSW port byte in hex (default ff; bf = SW:7 Free Play), written to DIR/cfg/$KOF_GAME.cfg
#   KOF_SAVERAM: a MAME nvram saveram file (the backup RAM, word-swapped) to power on with instead of a fresh one,
#                kept as DIR/saveram0 (init_sram.bin is then that backup RAM as the 68000 sees it at power-on)
#   KOF_BIOS (default euro)   KOF_EPOCH: the fixed power-on date (tools/mame/fixtime.c), unset = MAME's clock
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
D=$(realpath "$1"); cd "$D"
G=${KOF_GAME:-kof98}
rm -rf cfg nvram e_chunks debug.log debug.log.xz vidirq.bin vidirq.bin.xz frames.txt frames_video.tar.xz init_*.bin e[0-9]*_*.bin frame_*.bin
mkdir -p cfg
v=$((0x${KOF_DSW:-ff})); o=
for b in 0 1 2 3 4 5 6 7; do
  [ $(( (v >> b) & 1 )) -eq 0 ] && o="$o            <port tag=\":DSW\" type=\"DIPSWITCH\" mask=\"$((1 << b))\" defvalue=\"$((1 << b))\" value=\"0\" />
"
done
printf '<?xml version="1.0"?>\n<mameconfig version="10">\n    <system name="%s">\n        <input>\n%s        </input>\n    </system>\n</mameconfig>\n' "$G" "$o" > cfg/$G.cfg
cp cfg/$G.cfg cfg/$G.cfg.src
if [ -n "$KOF_SAVERAM" ]; then [ "$(realpath "$KOF_SAVERAM")" = "$D/saveram0" ] || cp "$KOF_SAVERAM" saveram0; mkdir -p nvram/$G; cp saveram0 nvram/$G/saveram; fi
PRE=
if [ -n "$KOF_EPOCH" ]; then
  [ -f "$ROOT/build/fixtime.so" ] || cc -shared -fPIC -O2 -o "$ROOT/build/fixtime.so" "$ROOT/tools/mame/fixtime.c"
  PRE=$ROOT/build/fixtime.so
fi
export KOF_CAPTURE_DIR=$D
LD_PRELOAD=$PRE "${KOF_MAME:-/usr/games/mame}" "$G" -rompath "${KOF_ROM_DIR:-/home/user/roms}" -bios "${KOF_BIOS:-euro}" \
  -video none -sound none -noreadconfig -skip_gameinfo -nothrottle -debug -debugger none -debuglog \
  -debugscript "$ROOT/tools/mame/start.cmd" -autoboot_delay 0 -autoboot_script "$ROOT/tools/mame/capture_chain_vidirq.lua" \
  -cfg_directory cfg -nvram_directory nvram > mame.log 2>&1 &
M=$!
python3 "$ROOT/tools/cap_compact.py" pack "$D" --pid $M > compact.log 2>&1 &
P=$!
python3 "$ROOT/tools/cap_compact.py" stream "$D/debug.log" --pid $M >> compact.log 2>&1 & X1=$!
python3 "$ROOT/tools/cap_compact.py" stream "$D/vidirq.bin" --pid $M >> compact.log 2>&1 & X2=$!
st=0; wait $M || st=$?
wait $P; wait $X1; wait $X2
ls frame_*.bin > /dev/null 2>&1 && { tar cf - --sort=name --mtime=@0 --owner=0 --group=0 frame_*.bin | xz -6 -T1 > frames_video.tar.xz; rm -f frame_*.bin; }
echo "mame status $st"
python3 "$ROOT/tools/cap_compact.py" ls "$D" | tail -1
ls -la debug.log.xz vidirq.bin.xz
exit $st
