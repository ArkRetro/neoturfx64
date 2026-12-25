#!/bin/sh
# Builds the timing cartridge kof98-video-bench.z64 (docs/MISTER_BENCH.md) from
# the user's MAME 0.264 files: the 241 combat frames 7060-7300 and the 39
# attract frames, captured in MAME from that ROM. Nothing it makes goes in git.
#
#   tools/build_bench.sh [OUTPUT_DIR]       (default: the repository root)
#
# Environment: KOF98_ZIP, NEOGEO_ZIP (the ROM sets, as for make), KOF_MAME
# (MAME 0.264 binary, as for tools/capture_video.py). MAME is only run for
# the captures that are not in build/capture/ yet.
set -eu
cd "$(dirname "$0")/.."
OUT_DIR=${1:-.}
FIRST=7060 LAST=7300

# ROM regions checked against MAME 0.264, sprite tiles, palette levels
make -j1 build/rom/.verified romfs/sprites.pak
[ -f build/capture/lut/lut.bin ] || python3 tools/capture_video.py lut --lut --last 3

# attract: the 39 frames of make capture
attract=$(make -s print-CAPTURE_FRAMES)
need=0
for f in $(echo "$attract" | tr , ' '); do
    [ -f "build/capture/attract/frame_$(printf %06d "$f").bin" ] || need=1
done
[ $need = 0 ] || python3 tools/capture_video.py attract --frames "$attract"

# combat: frames 7060-7300 of the match of make capture-play (taken from it if it was captured, else only those)
set_name=play_6900_8460
for f in $(seq $FIRST $LAST); do
    [ -f "build/capture/$set_name/frame_$(printf %06d "$f").bin" ] || { set_name=bench_play; break; }
done
if [ $set_name = bench_play ]; then
    need=0
    for f in $(seq $FIRST $LAST); do
        [ -f "build/capture/bench_play/frame_$(printf %06d "$f").bin" ] || need=1
    done
    [ $need = 0 ] || python3 tools/capture_video.py bench_play --frames "$(seq -s, $FIRST $LAST)" \
        --inputs "$(cat tools/mame/play_inputs.txt)" --last $((LAST + 2))
fi

# the cartridge's files: combat first, then attract
rm -rf build/bench/romfs
python3 tools/build_romfs.py --out build/bench/romfs "$set_name:$FIRST-$LAST" attract
ln -s "$PWD/romfs/sprites.pak" build/bench/romfs/sprites.pak
rm -f build/kof98-video-bench.dfs kof98-video-bench.z64
make -j1 kof98-video-bench.z64
[ "$OUT_DIR" = . ] || { mkdir -p "$OUT_DIR"; cp kof98-video-bench.z64 "$OUT_DIR/"; }
ls -l "$OUT_DIR/kof98-video-bench.z64"
