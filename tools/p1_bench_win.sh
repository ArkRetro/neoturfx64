#!/bin/sh
# tools/p1_bench_win.sh CAPTURE DIR NAME [STEPS]: the P1 measurement cartridge's start and controls for a phase's
# heaviest stretch of STEPS (300) steps (tools/p1_window.py: the most MAME interrupts per step), after
# tools/p1_phase.sh CAPTURE DIR NAME: the exact run's state at the stretch's interrupt (nathost NATHOST_P1STATE=n:FILE,
# again through tools/check_native.sh) into DIR/NAME_w.st, and p1host's controls from it into DIR/NAME_w.in (P1_INTAB,
# its STEPS steps checked against MAME as in p1_phase.sh: DIR/NAME_w.cmp). Then:
#   make pulstar-p1.z64 P1_STATE=DIR/NAME_w.st P1_IN=DIR/NAME_w.in KOF_FRAME_LOG=1
# and tools/run_ares.py --until 'KOF P1 END', tools/p1_work.py on its log.
set -e
c=$1; S=$2; n=$3; W=${4:-300}
start=$(sed -n 's/^nathost: P1 state at interrupt //p' $S/$n.exact)
set -- $(python3 tools/p1_window.py $S/$n.irqtab $start $W)
k=$1; echo "$c: stretch from interrupt $k (step $2): MAME $3 interrupts in $4 steps" | tee $S/${n}_w.txt
NATIVE_NODIFF=1 NATIVE_NSCHED=1 NATHOST_P1STATE=$k:$S/${n}_w.st nice -n 19 sh tools/check_native.sh $c > $S/${n}_w.exact 2>&1 ||
  { echo "$c: exact run failed ($S/${n}_w.exact)"; exit 1; }
last=$(tail -1 $S/$n.irqtab | cut -d' ' -f1)
nin=$(python3 tools/capfiles.py count build/cap/$c)
P1_DSW=bf P1_INTAB=$S/${n}_w.in ./build/p1/p1host build/prog/p68k.bin build/rom/sp-s2.sp1 $S/${n}_w.st $S/$n.irqtab $S/$n.ports \
  build/cap/$c/inputs.txt /dev/stdout $W 2> $S/${n}_w.p1err |
  python3 tools/p1cmp.py build/cap/$c - --irq0 $((last - nin + 1)) --show 400 > $S/${n}_w.cmp || true
tail -1 $S/${n}_w.p1err; head -1 $S/${n}_w.cmp
