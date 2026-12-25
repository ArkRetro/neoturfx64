#!/bin/sh
# tools/pul_tree.sh REV DIR: a git worktree of REV in DIR (made if missing) ready to build Pulstar's cartridges and
# host checks of REV without rebuilding what does not depend on the commit (lane C; tools/pul_validate.sh and
# tools/pul_bench.sh). REV's native code is made again with REV's recompiler (tools/gen_native.sh: REV's
# tools/native68k.py and nat_hand_pulstar.h on PUL_REF's traces). From PUL_REF (default /home/user/pul-b, only read):
# build/rom and build/cap (symlinks), the traces (symlinks), and copies of the ROM-derived inputs (build/prog,
# build/recomp, build/capture, build/z80, build/host, romfs/sprites.pak, the cartridge's romfs build/pulstar/romfs and
# blk, the logo and eyecatch, and build/native's hot list, overlay placement, ROM sites and I-cache layout). The
# copies are made newer than REV's sources, so make does not rebuild them: a REV that changes how they are made
# (build_game_romfs.py, recompz80.py, the I-cache layout) needs PUL_REF regenerated first.
# Prints "native: same" or "native: differs" (REV's native code against PUL_REF's build/native/pulstar_native.c).
set -e
REV=${1:?usage: tools/pul_tree.sh REV DIR}; DIR=${2:?usage: tools/pul_tree.sh REV DIR}
ROOT=$(cd "$(dirname "$0")/.." && pwd); REF=${PUL_REF:-/home/user/pul-b}
SHA=$(git -C "$ROOT" rev-parse --short=7 "$REV^{commit}")
[ -d "$DIR" ] || git -C "$ROOT" worktree add --detach "$DIR" "$SHA" > /dev/null
cd "$DIR"
mkdir -p build/native build/pulstar build/trace romfs
ln -sfn "$REF/build/rom" build/rom; ln -sfn "$REF/build/cap" build/cap
for t in "$REF"/build/trace/*.jsonl; do ln -sfn "$t" build/trace/; done
for d in prog recomp capture z80 host; do rm -rf build/$d; cp -rp "$REF/build/$d" build/; done
cp -p "$REF/romfs/sprites.pak" romfs/
for d in romfs blk logo eyecatch; do [ -d "$REF/build/pulstar/$d" ] && { rm -rf build/pulstar/$d; cp -rp "$REF/build/pulstar/$d" build/pulstar/; }; done
for f in hot.txt ovl_place.txt pulstar_romsites.txt pulstar_layout.ld nat_flags.cfg; do [ -f "$REF/build/native/$f" ] && cp -p "$REF/build/native/$f" build/native/; done
ln -sfn "$REF/build/native/ovl_prof.txt" build/native/ovl_prof.txt
find build/prog build/recomp build/capture build/z80 build/host romfs build/pulstar -type f -exec touch {} +
touch build/pulstar/romfs/romfs.md5 build/native/hot.txt build/native/ovl_place.txt build/native/pulstar_romsites.txt build/native/pulstar_layout.ld 2>/dev/null || true
sh tools/gen_native.sh > build/gen_native.log 2>&1 || { echo "native: gen_native.sh failed ($DIR/build/gen_native.log)"; exit 1; }
cmp -s build/native/pulstar_native.c "$REF/build/native/pulstar_native.c" && echo "native: same" || echo "native: differs"
