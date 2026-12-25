#!/bin/sh
# tools/p1_ares_win.sh DIR NAME DISPLAY [make args]: the P1 measurement cartridge of DIR/NAME_w.st and DIR/NAME_w.in
# (tools/p1_bench_win.sh) in ares (KOF_EMULATOR; tools/run_ares.py on Xvfb DISPLAY, until "KOF P1 END" or 400 s),
# then tools/p1_work.py on its log (DIR/ares_NAME/ares.log; out: DIR/NAME_w.work). make args: e.g. P1_ZPROF=3,300
# P1_ZPROF_MIN=240 (then tools/p1_zprof.py on the log and the ELF, DIR/NAME_w.zprof). One ares at a time.
set -e
S=$1; n=$2; d=$3; shift 3
rm -f build/pulstar/romfs-p1/p1in.bin
nice make -j3 pulstar-p1.z64 P1_STATE=$S/${n}_w.st P1_IN=$S/${n}_w.in KOF_FRAME_LOG=1 "$@" > $S/${n}_w.make 2>&1 ||
  { echo "$n: make failed ($S/${n}_w.make)"; exit 1; }
cp pulstar-p1.z64 $S/${n}_w.z64
python3 tools/run_ares.py --rom $S/${n}_w.z64 --display $d --seconds 400 --shot-every 10000 --out $S/ares_$n --until 'KOF P1 END' > $S/${n}_w.ares 2>&1
python3 tools/p1_work.py $S/ares_$n/ares.log $n | tee $S/${n}_w.work
if [ -n "$*" ]; then python3 tools/p1_zprof.py $S/ares_$n/ares.log build/pulstar-p1.elf 30 > $S/${n}_w.zprof; head -12 $S/${n}_w.zprof; fi
grep -q 'KOF P1 END' $S/ares_$n/ares.log || echo "$n: no KOF P1 END in the log"
grep -m3 'KOF ERROR\|ASSERTION' $S/ares_$n/ares.log || true
rm -f $S/${n}_w.z64
