#!/bin/sh
# Builds the CPU timing cartridge kof98-cpu-bench.z64 (docs/MISTER_BENCH.md,
# src/cpu_main.c CPU_BENCH) from the user's ROM and MAME 0.264 captures of it:
# the recompiled 68000 replays the attract (capture chain_pv, power-on to frame
# 1300) and the combat (chain_pv_cmb, to frame 3300 with tools/inputs_combat.py
# controls) as tools/test_cpu_ares.py does, checks every vertical-blank
# interrupt against MAME and shows the times on screen. Nothing it makes goes
# in git.
#
#   tools/build_cpu_bench.sh [OUTPUT_DIR]       (default: the repository root)
#
# Environment: KOF98_ZIP, NEOGEO_ZIP (the ROM sets, as for make; MAME is given
# their directory as -rompath), KOF_MAME (MAME 0.264 binary), MAME_SRC (MAME
# 0.264 source tree, for tools/check_chain.sh). MAME is only run for the
# captures and traces that are not in build/cap/ yet.
set -eu
cd "$(dirname "$0")/.."
ROOT=$PWD
OUT_DIR=${1:-.}
KOF98_ZIP=${KOF98_ZIP:-/home/user/roms/kof98.zip}
ROM_DIR=$(dirname "$(realpath "$KOF98_ZIP")")
MAME=${KOF_MAME:-/usr/games/mame}
BENCH=build/cpu_bench/romfs

# ROM regions checked against MAME 0.264, the 68000 program image
make -j1 build/rom/.verified build/prog/p68k.bin
[ -f build/cap/combat_inputs.txt ] || python3 tools/inputs_combat.py build/cap/combat_inputs.txt

# the two chained captures (recipe kept in each run.sh, read by check_chain.sh)
capture() { # NAME COUNT END_FRAME TRACE INPUTS
    d=build/cap/$1
    [ -f $d/frames.txt ] && [ -f $d/run.sh ] && return 0
    mkdir -p $d
    cat > $d/run.sh <<EOF
#!/bin/sh
# power-on chain capture + lane B video frames from the same run (hwchain HWCHAIN_VIDEO)
cd "\$(dirname "\$0")"
rm -rf cfg nvram
export KOF_CAPTURE_DIR=\$PWD KOF_FIRST=1 KOF_COUNT=$2 KOF_END_FRAME=$3 KOF_TRACE=$4 KOF_INPUTS=$5
export KOF_CAPTURE_FRAMES=\${FRAMES:-100,292,300,600,960,1200}
exec $MAME kof98 -rompath $ROM_DIR -bios euro -video none -sound none -skip_gameinfo -nothrottle -debug -debugger none -debuglog -debugscript $ROOT/tools/mame/start.cmd -autoboot_delay 0 -autoboot_script $ROOT/tools/mame/capture_chain_video.lua -cfg_directory cfg -nvram_directory nvram > mame.log 2>&1
EOF
    chmod +x $d/run.sh
    $d/run.sh
}
capture chain_pv 2000 1300 1:1 ''
capture chain_pv_cmb 4000 3300 '' $ROOT/build/cap/combat_inputs.txt

# the instruction traces that split hot code from the cartridge overlays
[ -f build/cap/tr_attract/pcs.jsonl ] || tools/run_trace.sh build/cap/tr_attract 4000
[ -f build/cap/tr_combat/pcs.jsonl ] || tools/run_trace.sh build/cap/tr_combat 6000 build/cap/combat_inputs.txt

# recompiled code split for the cartridge, checked against both captures
CHAIN_CAPTURES=none HW_CAPTURES=none HWV_CAPTURES="chain_pv chain_pv_cmb" RECOMP_HOT=${RECOMP_HOT:-0.01} \
    tools/check_chain.sh

# the outside world of each capture in read order, then the cartridge's files
inputs() { i=$(sed -n 's/.*KOF_INPUTS=\([^ ]*\).*/\1/p' build/cap/$1/run.sh); echo ${i:-/dev/null}; }
mkdir -p build/cpu_bench
for s in a:chain_pv c:chain_pv_cmb; do
    c=${s#*:}
    HWCHAIN_INPUTS=$(inputs $c) HWCHAIN_EXT_OUT=build/cpu_bench/ext_${s%%:*}.bin \
        build/recomp_ovl/hwchain build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c > /dev/null
done
rm -rf $BENCH
python3 tools/build_cpu_romfs.py build/cap/chain_pv build/cpu_bench/ext_a.bin $BENCH a
python3 tools/build_cpu_romfs.py build/cap/chain_pv_cmb build/cpu_bench/ext_c.bin $BENCH c
rm -f build/kof98-cpu-bench.dfs kof98-cpu-bench.z64
make -j1 kof98-cpu-bench.z64 CPU_BENCH_ROMFS=$BENCH
[ "$OUT_DIR" = . ] || { mkdir -p "$OUT_DIR"; cp kof98-cpu-bench.z64 "$OUT_DIR/"; }
ls -l "$OUT_DIR/kof98-cpu-bench.z64"
