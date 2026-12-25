#!/bin/sh
# build.sh: kof98.z64 (production cartridge) from the user's MAME 0.264 sets.
#
#   ./build.sh [kof98.zip] [neogeo.zip]
#
# Everything comes from those two files (CLAUDE.md): the ROM regions are
# checked by content against MAME 0.264 (tools/verify_rom.py), then
# extracted, converted and compiled. The recompilers also need MAME 0.264
# runs of that ROM: which code runs (68000 and Z80 traces) and the video's
# palette captures. They are made the first time, about one hour of MAME,
# and kept in build/ for later builds. Nothing is downloaded and nothing
# derived from the ROM goes in git. Step by step: docs/BUILD.md.
#
# Environment (all optional):
#   KOF98_ZIP, NEOGEO_ZIP  the sets, when not given as arguments
#                          (default /home/user/roms/*.zip)
#   N64_INST               libdragon toolchain (the Makefile's default)
#   KOF_MAME               MAME 0.264 binary (default: mame on PATH, then
#                          /usr/games/mame); only when a capture is missing
#   MAME_SRC               MAME 0.264 source tree: the 68000 interrupt
#                          sampling points come from it (tools/check_chain.sh)
#   KOF_CAPTURES_FROM      colon-separated checkouts of this repository whose
#                          build/ already holds captures of the same ROM: they
#                          are linked instead of running MAME again
#   KOF_VALIDATE=1         also the Z80 trace bench (tools/test_z80_recomp.py)
#   BUILD_LOG              detailed log (default build/build.log)
set -eu
cd "$(dirname "$0")"
ROOT=$PWD
mkdir -p build
LOG=${BUILD_LOG:-$ROOT/build/build.log}
: > "$LOG"
T0=$(date +%s)

say() { printf '[%s] %s\n' "$(date '+%H:%M:%S')" "$*" | tee -a "$LOG"; }
die() {
	say "ERROR: $*"
	printf '\nLast lines of %s:\n' "$LOG"
	tail -n 25 "$LOG" | sed 's/^/  | /'
	exit 1
}
# step TITLE CMD...: runs CMD with its output in the log, timed
step() {
	t=$1; shift
	say "$t"
	printf '+ %s\n' "$*" >> "$LOG"
	s=$(date +%s)
	"$@" >> "$LOG" 2>&1 || die "$t failed (exit $?)"
	printf '  done in %ss\n' $(($(date +%s) - s)) | tee -a "$LOG"
}

say "KOF '98 N64 build, $(git rev-parse --short HEAD 2>/dev/null || echo 'no git') in $ROOT"
say "log: $LOG"

# ---------------------------------------------------------------- inputs
KOF98_ZIP=${1:-${KOF98_ZIP:-/home/user/roms/kof98.zip}}
NEOGEO_ZIP=${2:-${NEOGEO_ZIP:-/home/user/roms/neogeo.zip}}
for z in "$KOF98_ZIP" "$NEOGEO_ZIP"; do
	[ -f "$z" ] || die "not found: $z (usage: ./build.sh kof98.zip neogeo.zip)"
done
KOF98_ZIP=$(realpath "$KOF98_ZIP"); NEOGEO_ZIP=$(realpath "$NEOGEO_ZIP")
# MAME takes one -rompath with both sets as kof98.zip and neogeo.zip
if [ "$(dirname "$KOF98_ZIP")" = "$(dirname "$NEOGEO_ZIP")" ] &&
   [ "$(basename "$KOF98_ZIP")" = kof98.zip ] && [ "$(basename "$NEOGEO_ZIP")" = neogeo.zip ]; then
	ROM_DIR=$(dirname "$KOF98_ZIP")
else
	ROM_DIR=$ROOT/build/romset
	mkdir -p "$ROM_DIR"
	cp -f "$KOF98_ZIP" "$ROM_DIR/kof98.zip"; cp -f "$NEOGEO_ZIP" "$ROM_DIR/neogeo.zip"
	KOF98_ZIP=$ROM_DIR/kof98.zip; NEOGEO_ZIP=$ROM_DIR/neogeo.zip
fi
say "sets: $KOF98_ZIP, $NEOGEO_ZIP"
export KOF98_ZIP NEOGEO_ZIP KOF_ROM_DIR="$ROM_DIR"

# ---------------------------------------------------------------- dependencies
say "checking dependencies"
if [ -z "${N64_INST:-}" ]; then	# the Makefile's default, else tools/setup_wsl.sh's
	N64_INST=$(sed -n 's/^N64_INST ?= //p' Makefile)
	[ -d "$N64_INST" ] || N64_INST=/opt/libdragon
fi
export N64_INST
need_tool() { command -v "$1" >/dev/null 2>&1 || die "missing: $1 ($2)"; }
need_tool make "GNU make"
need_tool cc "host C compiler (gcc)"
need_tool gcc "host C compiler (gcc)"
need_tool python3 "Python 3.8 or later"
need_tool git "git"
python3 -c 'import sys; sys.exit(sys.version_info < (3, 8))' || die "Python 3.8 or later needed ($(python3 -V 2>&1))"
for f in bin/mips64-elf-gcc bin/n64tool bin/n64sym bin/mkdfs include/n64.mk; do
	[ -e "$N64_INST/$f" ] || die "libdragon toolchain incomplete: $N64_INST/$f (set N64_INST)"
done
printf '  make %s\n  cc %s\n  python %s\n  mips64-elf-gcc %s\n  N64_INST %s\n' \
	"$(make --version | head -1)" "$(cc --version | head -1)" "$(python3 -V 2>&1)" \
	"$("$N64_INST/bin/mips64-elf-gcc" --version | head -1)" "$N64_INST" | tee -a "$LOG"
if [ -z "${MAME_SRC:-}" ]; then	# tools/setup_wsl.sh's, else the development machine's
	MAME_SRC=/opt/mame0264
	[ -d "$MAME_SRC" ] || MAME_SRC=/home/user/ws-anim-tools/mame0264
fi
[ -f "$MAME_SRC/src/devices/cpu/m68000/m68000-sdf.cpp" ] ||
	die "MAME 0.264 source tree not found at $MAME_SRC (set MAME_SRC): the 68000 interrupt points come from it"
export MAME_SRC
say "  MAME source: $MAME_SRC"

# ---------------------------------------------------------------- the ROM
step "checking the ROM regions against MAME 0.264 (CRC-32, SHA-1) and extracting them" \
	python3 tools/verify_rom.py "$KOF98_ZIP" "$NEOGEO_ZIP" build/rom
touch build/rom/.verified

# ---------------------------------------------------------------- captures
# Each: a file that marks it done | where it lives under build/ | the command.
CAPTURE_FRAMES=$(make -s print-CAPTURE_FRAMES)
LAST_FRAME=$(echo "$CAPTURE_FRAMES" | tr ',' '\n' | sort -n | tail -1)
cat > build/captures.txt <<EOF
capture/lut/lut.bin|capture/lut|python3 tools/capture_video.py lut --lut --last 3 --roms $ROM_DIR
capture/attract/frame_$(printf '%06d' "$LAST_FRAME").bin|capture/attract|python3 tools/capture_video.py attract --frames $CAPTURE_FRAMES --roms $ROM_DIR
cap/tr_attract/pcs.jsonl|cap/tr_attract|tools/run_trace.sh build/cap/tr_attract 4000
cap/tr_combat/pcs.jsonl|cap/tr_combat|tools/run_trace.sh build/cap/tr_combat 6000 build/cap/combat_inputs.txt
cap/tr_live/pcs.jsonl|cap/tr_live|tools/run_trace.sh build/cap/tr_live 6000
cap/chain_live/frames.txt|cap/chain_live|(made by tools/build_kof98.sh)
z80/boot/z80trace.log|z80/boot|tools/mame/run_trace_z80.sh $ROM_DIR build/z80/boot -1 560
z80/tr1/z80trace.log|z80/tr1|tools/mame/run_trace_z80.sh $ROM_DIR build/z80/tr1 545 60
z80/tr2/z80trace.log|z80/tr2|tools/mame/run_trace_z80.sh $ROM_DIR build/z80/tr2 4170 120
z80/io_boot/z80io_boot.log|z80/io_boot|tools/mame/run_capture_z80_io.sh $ROM_DIR build/z80/io_boot 4290
z80/cover/cover_pcs.txt|z80/cover|python3 tools/z80_cover.py --rom-dir $ROM_DIR
z80/cov_attract/pcs_m1.txt|z80/cov_attract|tools/run_trace_z80_pcs.sh build/z80/cov_attract 600 6000
z80/cov_combat/pcs_m1.txt|z80/cov_combat|tools/run_trace_z80_pcs.sh build/z80/cov_combat 600 9000 build/cap/combat_inputs.txt
EOF
mkdir -p build/cap build/capture build/z80 build/audio
[ -f build/cap/combat_inputs.txt ] || step "combat input script" python3 tools/inputs_combat.py build/cap/combat_inputs.txt
[ -f build/audio/catalogue.json ] || step "sound command catalogue (from 242-m1)" \
	sh -c 'python3 tools/sound_driver.py build/rom/242-m1.m1 > build/audio/catalogue.json'

# captures already made in another checkout of the same ROM: linked
if [ -n "${KOF_CAPTURES_FROM:-}" ]; then
	echo "$KOF_CAPTURES_FROM" | tr ':' '\n' | while read -r src; do
		[ -n "$src" ] || continue
		while IFS='|' read -r mark dir cmd; do
			[ -e "build/$mark" ] && continue
			[ -e "$src/build/$mark" ] || continue
			rm -rf "build/$dir"; mkdir -p "$(dirname "build/$dir")"
			ln -s "$(realpath "$src/build/$dir")" "build/$dir"
			say "  capture build/$dir linked from $src"
		done < build/captures.txt
	done
fi

MISSING=$(while IFS='|' read -r mark dir cmd; do [ -e "build/$mark" ] || echo "$dir"; done < build/captures.txt)
if [ -n "$MISSING" ]; then
	say "captures to make with MAME 0.264: $(echo $MISSING)"
	KOF_MAME=${KOF_MAME:-$(command -v mame || echo /usr/games/mame)}
	[ -x "$KOF_MAME" ] || die "MAME 0.264 needed for the captures above (set KOF_MAME)"
	v=$("$KOF_MAME" -version 2>/dev/null | cut -d' ' -f1)
	[ "$v" = 0.264 ] || die "MAME 0.264 needed, $KOF_MAME is $v"
	export KOF_MAME
	say "  MAME: $KOF_MAME ($v)"
	while IFS='|' read -r mark dir cmd; do
		[ -e "build/$mark" ] && continue
		case $cmd in "(made by"*) continue ;; esac
		step "MAME capture build/$dir" sh -c "$cmd"
		[ -e "build/$mark" ] || die "MAME capture build/$dir did not write build/$mark"
	done < build/captures.txt
else
	say "all captures present: MAME not needed"
fi

# ---------------------------------------------------------------- Z80 code
G=build/z80/gen
mkdir -p $G
step "splitting the power-on Z80 trace between sm1 and m1" \
	python3 tools/z80_boot_split.py build/z80/boot $G/pcs_sm1.txt $G/pcs_m1.txt
step "recompiling the Z80 sound driver (242-m1)" \
	python3 tools/recompz80.py build/rom/242-m1.m1 $G/kof98_z80.c \
	build/z80/tr1/z80trace.log build/z80/tr2/z80trace.log build/z80/cover/cover_pcs.txt \
	build/z80/cov_attract/pcs_m1.txt build/z80/cov_combat/pcs_m1.txt $G/pcs_m1.txt
step "recompiling the BIOS sound ROM (sm1)" \
	python3 tools/recompz80.py build/rom/sm1.sm1 $G/sm1_z80.c --name z80b $G/pcs_sm1.txt
if [ "${KOF_VALIDATE:-0}" = 1 ]; then
	step "Z80 trace bench against MAME (tr1, tr2, power-on)" \
		python3 tools/test_z80_recomp.py build/rom/242-m1.m1 --out build/z80/bench \
		--pcs build/z80/tr1/z80trace.log build/z80/tr2/z80trace.log build/z80/cover/cover_pcs.txt \
		build/z80/cov_attract/pcs_m1.txt build/z80/cov_combat/pcs_m1.txt \
		--traces build/z80/tr1 build/z80/tr2 --bios build/rom/sm1.sm1 --boot build/z80/boot
fi

# ---------------------------------------------------------------- cartridge
export SND_GEN=$ROOT/$G Z80IO_LOG=$ROOT/build/z80/io_boot/z80io_boot.log
step "68000 recompilation, video and sound files, cartridges (tools/build_kof98.sh)" tools/build_kof98.sh
[ -f kof98.z64 ] || die "kof98.z64 was not written"

say "kof98.z64: $(wc -c < kof98.z64) bytes, sha256 $(sha256sum kof98.z64 | cut -d' ' -f1)"
[ -f kof98-check.z64 ] && say "kof98-check.z64 (validation build): $(wc -c < kof98-check.z64) bytes"
say "built in $(($(date +%s) - T0))s"
