#!/bin/sh
# tools/hot_layout.sh [DISPLAY]: build/native/hot_layout.ld, the hot code's order at the start of .text
# (Makefile NAT_LAYOUT), from a sampling profile of the bench's second demo fight (frames 9800-12200 of the attract
# with no controls; docs/CPU.md 10). Builds kof98-native.z64 with NAT_ZPROF and without a layout, runs it in ares
# on Xvfb display DISPLAY (default 91) and hands the log and the link map to tools/hot_layout.py. The result is a
# generated file of the build (it names the ROM's functions): never in git.
set -e
D=${1:-91}
rm -f build/kof98-native.elf
make -j8 kof98-native.z64 KOF_BENCH_AUTO=1 KOF_BENCH_FRAMES=12300 NAT_ZPROF=9800,12200 NAT_ZPROF_SHIFT=6 NAT_LAYOUT=
mkdir -p build/native/prof
cp build/kof98-native.map build/native/prof/zprof.map
python3 tools/test_kof98_ares.py --rom kof98-native.z64 --display $D --timeout 6900 > build/native/prof/zprof.txt 2>&1 || true
cp build/ares-kof98/ares.log build/native/prof/zprof.log
python3 tools/hot_layout.py build/native/prof/zprof.log build/native/prof/zprof.map --out build/native/hot_layout.ld
rm -f build/kof98-native.elf kof98-native.z64   # (the profile's cartridge: the next build links without NAT_ZPROF)
