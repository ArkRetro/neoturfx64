#!/bin/sh
# run_capture_z80_io.sh ROMPATH WORK FRAMES : capture_z80_io.lua (all Z80 I/O
# from power-on, with times). Fresh cfg/nvram every run, as run_trace_z80.sh.
set -e
ROM=$(realpath "$1"); W=$(realpath -m "$2"); HERE=$(dirname "$(realpath "$0")")
rm -rf "$W"; mkdir -p "$W/cfg" "$W/nvram"
cd "$W"
printf 'g\n' > start.cmd
KOF_CAPTURE_DIR="$W" KOF_IO_FRAMES="$3" "${KOF_MAME:-/usr/games/mame}" kof98 \
  -rompath "$ROM" -bios euro -video none -sound none -skip_gameinfo -nothrottle \
  -debug -debugger none -debugscript start.cmd -autoboot_delay 0 \
  -autoboot_script "$HERE/capture_z80_io.lua" \
  -cfg_directory cfg -nvram_directory nvram > mame.log 2>&1
