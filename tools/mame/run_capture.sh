#!/bin/sh
# run_capture.sh ROM_DIR WORK_DIR : capture_sound_latch.lua with -wavwrite 48 kHz.
set -e
ROM=$(realpath "$1"); W=$(realpath -m "$2"); HERE=$(dirname "$(realpath "$0")")
mkdir -p "$W/cfg" "$W/nvram" "$W/snap"
cd "$W"
printf 'g\n' > start.cmd
KOF_CAPTURE_DIR="$W" /usr/games/mame kof98 -rompath "$ROM" -bios euro -video none -sound none \
  -samplerate 48000 -wavwrite "$W/capture.wav" -skip_gameinfo -nothrottle -debug -debugger none \
  -debuglog -debugscript start.cmd -autoboot_delay 0 -autoboot_script "$HERE/capture_sound_latch.lua" \
  -cfg_directory cfg -nvram_directory nvram -snapshot_directory snap -snapname '%i' > mame.log 2>&1
