#!/bin/sh
# tools/p1_phase.sh CAPTURE DIR NAME: P1 on the host (docs/P1_SIN_MAQUINA.md) over a window capture's phase, from
# its first wait interrupt to the logic counter's reset at the phase change (or the capture's end), with the
# capture's controls; then tools/p1cmp.py (the work RAM at each step against MAME's) and tools/p1snd.py (the sound
# commands, byte and step). The exact run's files first, into DIR/NAME.*: the start state (NATHOST_P1STATE
# fKOF_FIRST, or AT: nathost's n or fF), the interrupts (NATHOST_IRQTAB), the sound latch's writes (NATHOST_P1SND) and the port reads from the window on (NATHOST_P1PORTS), through
# tools/check_native.sh (NATIVE_NODIFF). Out, also in DIR: NAME.in (p1host P1_INTAB: the measurement cartridge's
# P1_IN), NAME.load (P1_LOAD), NAME.snd (P1_SND), NAME.cmp and NAME.sndcmp. KEEP=1: the exact run's files kept from
# an earlier call. Needs build/p1/p1host (tools/p1host.sh) and nathost's inputs (tools/check_native.sh).
set -e
c=$1; S=$2; n=$3
F=$(sed -n 's/.*KOF_FIRST=\([0-9]*\).*/\1/p' build/cap/$c/run.sh | head -1)
[ -n "$F" ] || { echo "$c: not a window capture"; exit 2; }
if [ -z "$KEEP" ] || [ ! -f $S/$n.st ]; then
  lo=$(( (F - 2) * 202752 ))   # (below any cycle of the window: the port reads kept)
  rm -f "$S/$n.pfifo"; mkfifo "$S/$n.pfifo"
  awk -v lo=$lo '$2 >= lo' < "$S/$n.pfifo" > "$S/$n.ports" &
  NATIVE_NODIFF=1 NATIVE_NSCHED=1 NATHOST_P1PORTS=$S/$n.pfifo NATHOST_P1SND=$S/$n.xsnd NATHOST_IRQTAB=$S/$n.irqtab NATHOST_P1STATE=${AT:-f$F}:$S/$n.st \
    nice -n 19 sh tools/check_native.sh $c > $S/$n.exact 2>&1 || { : > "$S/$n.pfifo"; wait; echo "$c: exact run failed ($S/$n.exact)"; exit 1; }
  exec 3<>"$S/$n.pfifo"; exec 3>&-   # (a run that never opened the FIFO: the reader ends; read-write never blocks)
  wait; rm -f "$S/$n.pfifo"
fi
start=$(sed -n 's/^nathost: P1 state at interrupt //p' $S/$n.exact)
c0=$(awk -v n=$start '$1 == n {print $2}' $S/$n.irqtab)
last=$(tail -1 $S/$n.irqtab | cut -d' ' -f1)
nin=$(python3 tools/capfiles.py count build/cap/$c)
irq0=$((last - nin + 1))
P1_DSW=bf P1_INTAB=$S/$n.in P1_LOAD=$S/$n.load P1_SND=$S/$n.snd ./build/p1/p1host build/prog/p68k.bin build/rom/sp-s2.sp1 \
  $S/$n.st $S/$n.irqtab $S/$n.ports build/cap/$c/inputs.txt /dev/stdout 1000000 2> $S/$n.p1err |
  python3 tools/p1cmp.py build/cap/$c - --irq0 $irq0 --show 400 > $S/$n.cmp || true
python3 tools/p1snd.py build/cap/$c $S/$n.xsnd $c0 $S/$n.snd > $S/$n.sndcmp || true
echo "$c: $(tail -1 $S/$n.p1err)"; head -1 $S/$n.cmp; cat $S/$n.sndcmp
