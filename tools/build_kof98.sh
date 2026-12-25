#!/bin/sh
# Builds the integrated cartridges kof98.z64 (production) and kof98-check.z64
# (validation: the capture's files too) (src/kof_main.c,
# docs/INTEGRATION.md) from the user's ROM and MAME 0.264 captures of it:
# lane A's recompiled 68000 (code map from the attract and combat traces plus
# the 6000-frame attract trace tr_live), lane B's video files (romfs/), lane C's
# live sound side (the generated Z80 code in SND_GEN, the Makefile's) and, from
# a power-on capture with no input to frame 6000 (build/cap/chain_live), what
# the run is checked against: the outside world's reads (Z80 replies, ports),
# MAME's interrupt cycles and RAM, the pictures, and MAME's power-on Z80 I/O
# (Z80IO_LOG). Nothing it makes goes in git.
#
#   tools/build_kof98.sh
#
# Environment: as tools/build_cpu_bench.sh (KOF98_ZIP, KOF_MAME, MAME_SRC);
# Z80IO_LOG: lane C's power-on Z80 I/O capture (default ../kof-c/build/z80/io_boot/z80io_boot.log).
# MAME runs only for the captures and traces not in build/cap/ yet; lane A's
# tr_attract, tr_combat and combat_inputs.txt must be there
# (tools/build_cpu_bench.sh makes them).
set -eu
cd "$(dirname "$0")/.."
ROOT=$PWD
KOF98_ZIP=${KOF98_ZIP:-/home/user/roms/kof98.zip}
ROM_DIR=$(dirname "$(realpath "$KOF98_ZIP")")
MAME=${KOF_MAME:-/usr/games/mame}
Z80IO_LOG=${Z80IO_LOG:-../kof-c/build/z80/io_boot/z80io_boot.log}
OUT=build/kof98/romfs
# the uPD4990A's clock at power-on: MAME takes it from the host clock when the
# machine starts; chain_live's (2026-12-06 06:43:54, a Sunday) is read off the
# time its BIOS shifts out of the calendar (docs/INTEGRATION.md)
CALENDAR=${CALENDAR:-2026-12-06 06:43:54}
# the generated Z80 code (kof98_z80.c, sm1_z80.c from tools/recompz80.py with
# lane C's PC lists; ROM-derived, never in git): the Makefile's SND_GEN, also
# for the host checks of check_chain.sh
export SND_GEN=${SND_GEN:-build/z80/gen}

make -j1 build/rom/.verified build/prog/p68k.bin romfs/sprites.pak romfs/frames.txt
# the pictures checked: the frame numbers of lane B's attract set, in this run's frame_done count
FRAMES=$(sed 's/attract-0*//' romfs/frames.txt | tr '\n' ',' | sed 's/,$//')
d=build/cap/chain_live
if [ ! -f $d/frames.txt ]; then
    mkdir -p $d
    cat > $d/run.sh <<EOF
#!/bin/sh
# power-on chain capture, no input, to frame 6000 + lane B video frames of the same run (kof98.z64, docs/INTEGRATION.md)
cd "\$(dirname "\$0")"
rm -rf cfg nvram
export KOF_CAPTURE_DIR=\$PWD KOF_FIRST=1 KOF_COUNT=8000 KOF_END_FRAME=6000 KOF_TRACE= KOF_INPUTS=
export KOF_CAPTURE_FRAMES=\${FRAMES:-$FRAMES}
exec $MAME kof98 -rompath $ROM_DIR -bios euro -video none -sound none -skip_gameinfo -nothrottle -debug -debugger none -debuglog -debugscript $ROOT/tools/mame/start.cmd -autoboot_delay 0 -autoboot_script $ROOT/tools/mame/capture_chain_video.lua -cfg_directory cfg -nvram_directory nvram > mame.log 2>&1
EOF
    chmod +x $d/run.sh
    $d/run.sh
fi
[ -f build/cap/tr_live/pcs.jsonl ] || tools/run_trace.sh build/cap/tr_live 6000
# the same to frame 7400 (lane A's): the code past frame 6362 (BIOS calendar
# code, the code copied to work RAM at 0x10045a)
[ -f build/cap/tr_live7400/pcs.jsonl ] || tools/run_trace.sh build/cap/tr_live7400 7400

# recompiled code split for the cartridge (code map with tr_live and tr_live7400), checked
# through chain_live (vbl_early.txt made there)
CHAIN_CAPTURES=none HW_CAPTURES=none HWV_CAPTURES=chain_live RECOMP_HOT=${RECOMP_HOT:-0.01} \
    tools/check_chain.sh

# the capture's outside world in read order; the frames handed over checked against MAME's
mkdir -p build/kof98
HWCHAIN_INPUTS=/dev/null HWCHAIN_VIDEO=$d HWCHAIN_EXT_OUT=build/kof98/ext.bin \
    build/recomp_ovl/hwchain build/prog/p68k.bin build/rom/sp-s2.sp1 $d 2>&1 | grep -v '^PORT' || true

python3 tools/build_kof98_romfs.py $d build/kof98/ext.bin $OUT romfs "$Z80IO_LOG" --calendar "$CALENDAR"
rm -f build/kof98.dfs build/kof98-check.dfs kof98.z64 kof98-check.z64
make -j1 kof98.z64
make -j1 kof98-check.z64
ls -l kof98.z64 kof98-check.z64
