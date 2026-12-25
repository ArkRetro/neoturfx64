#!/bin/sh
# tools/check_native.sh: the native kof98 code (tools/native68k.py, build/native/kof98_native.c) on lane B's nhw
# through src/native/nat_nhw.c (kof98-native.z64's glue), from power-on on the host (tools/recomp/nathost.c), then
# tools/framediff.py compare of each run's per-frame dump against the MAME capture. Needs build/native/kof98_native.c
# (python3 tools/native68k.py), build/recomp/irqpoints.c (tools/check_chain.sh) and the captures.
#   tools/check_native.sh [CAPTURE...]     (default: chain_live chain_live7300 chain_play)
# A capture from a window (KOF_FIRST > 1) is compared from its first interrupt, the run's at the same MAME cycle; the
# DIP switches are those of the capture's cfg/$GAME.cfg.
# NATIVE_HOT=FILE (tools/native_hot.sh): also count, per function, the interrupts in which it ran (native_rt.h
# NAT_HOTPROF), into FILE.CAPTURE for each capture; with NATHOST_CYC=F0:F1:OUT too, per interrupt in [F0, F1), each
# function's entries, 68000 cycles and first entry's cycle into OUT (native_rt.h nat_cyc_at)
set -e
# GAME (tools/game.py, default pulstar): its native code build/native/$GAME_native.c (kof98: kof98_native.c) and its
# captures' cfg/$GAME.cfg; pulstar's default capture chain_boot
GAME=${GAME:-turfmast}
SRC=build/native/${GAME}_native.c; DEFCAPS=chain_boot
[ $GAME = kof98 ] && DEFCAPS="chain_live chain_live7300 chain_play"
GDEF=-DGAME_$(echo $GAME | tr a-z A-Z)   # GAME_KOF98: its protection in nhw.c; GAME_PULSTAR: its driver in snd_proto.c
make -s build/recomp/m68k_irqpoints.py build/recomp/irqpoints.c   # (the Makefile stops unless they are MAME 0.264's, IRQPOINTS_MD5)
O=build/native/host; mkdir -p $O
# NATIVE_XCF="-D...": more defines for the host build (e.g. -DLSPC_PRE_CHECK, src/lspc.c's check build of its kept SCB3 parse)
CF="-O1 -w -DM68K_BUS32 -I src -I tools/recomp $NATIVE_XCF"
# NAT_HAND_DIFF=1: each call that a hand-written function (tools/recomp/nat_hand.h) takes by its own path runs
# again through the generated one from the same state, and the two must leave everything equal (else it stops)
# NATIVE_OVL=1: the overlay build instead (tools/native68k.py --ovl-dir build/native/ovl: main.c and the groups, each
# group's entry called directly, NAT_OVL_HOST; the N64 loads them into their windows)
N=${GAME}_native; H=
[ -n "$NATIVE_HOT" ] && N=${GAME}_native_hot && H=-DNAT_HOTPROF
[ -n "$NAT_HAND_DIFF" ] && N=${N}_hdiff && H="$H -DNAT_HAND_DIFF"
# NATIVE_TRACE=DIR: also the PCs the interpreter ran and the indirect JMP / JSR targets, into DIR/CAPTURE.jsonl (and DIR/CAPTURE.counts: each PC's runs)
# (nathost.c NAT_TRACE, tools/native68k.py --trace's format): the traces of the native code (docs/CPU.md, "Trazas")
[ -n "$NATIVE_TRACE" ] && N=${N}_trace && H="$H -DNAT_TRACE" && mkdir -p "$NATIVE_TRACE"
# NATIVE_POLLSTAT=1: the interrupt polls by why each was armed and whether it took the interrupt, on stderr (nat_nhw.c
# NAT_POLLSTAT; with nhw.c's rearm)
PS=; [ -n "$NATIVE_POLLSTAT" ] && N=${N}_pstat && PS=-DNAT_POLLSTAT && H="$H -DNAT_POLLSTAT"
# NATIVE_BUSSTAT=FILE: also each bus helper's calls per kind, address and PC (native_rt.h NAT_BUSSTAT), into FILE.CAPTURE
[ -n "$NATIVE_BUSSTAT" ] && N=${N}_bstat && H="$H -DNAT_BUSSTAT"
# NATIVE_BLKCNT=FILE (the code made with tools/native68k.py NATIVE_BLKCNT=1): each block's runs added to FILE (native_rt.h NAT_BLKCNT)
[ -n "$NATIVE_BLKCNT" ] && N=${N}_blk && H="$H -DNAT_BLKCNT" && export NATHOST_BLK="$NATIVE_BLKCNT"
# NATIVE_PICS_LIVE=1 (with NATIVE_PICS): nhw.c with live VRAM and the beam guard (NHW_LIVE, docs/ARQ_NATIVA.md
# 3.2), the pictures built in bands as the guard asks (tools/recomp/nat_pics.c); everything that includes nhw.h
LV=; [ -n "$NATIVE_PICS_LIVE" ] && LV=-DNHW_LIVE && N=${N}_live && H="$H -DNHW_LIVE"
NC="cc $CF $H -DRECOMP_IRQCHECK -DNATIVE -DNAT_NHW -DNAT_FRAMEDUMP"
if [ -n "$NATIVE_INTERP" ]; then
  # NATIVE_INTERP=1: the bench cartridge's code (kof98-native-bench.z64): the overlay build's main file alone, its cold
  # functions as exact runs (native_rt.h NAT_OVL_INTERP)
  mkdir -p $O/ovl; N="kof98_native_interp"
  $NC -DNAT_OVL_INTERP -c build/native/ovl/main.c -o $O/$N.o
elif [ -n "$NATIVE_OVL" ]; then
  V=build/native/ovl; mkdir -p $O/ovl; N="kof98_native_ovl"; H="$H -DNAT_OVL_HOST"
  $NC -DNAT_OVL_HOST -c $V/main.c -o $O/ovl/main.o
  for f in $V/ovl_*.c; do b=${f##*/}; echo "$NC -DNAT_OVL_HOST -c $f -o $O/ovl/${b%.c}.o"; done | xargs -P ${NATIVE_JOBS:-2} -I{} sh -c {}
  ld -r -o $O/$N.o $O/ovl/main.o $(for f in $V/ovl_*.c; do b=${f##*/}; echo $O/ovl/${b%.c}.o; done)
else
  [ $O/$N.o -nt $SRC ] && [ $O/$N.o -nt tools/recomp/native_rt.h ] && [ $O/$N.o -nt src/native/nhw.h ] && [ $O/$N.o -nt tools/recomp/nat_hand.h ] && { [ ! -e tools/recomp/nat_hand_$GAME.h ] || [ $O/$N.o -nt tools/recomp/nat_hand_$GAME.h ]; } || $NC -c $SRC -o $O/$N.o
fi
cc -O1 -w $GDEF $LV $PS -I src -c src/native/nhw.c -o $O/nhw.o
# NATIVE_SCHED_CFLAGS: neo_sched.c's diagnostic builds: -DSCHED_COUNT (its calls per capture, on stderr),
# -DSCHED_WINRUN_CHECK (win_run's slices against slice's, neo_sched.c), -DSCHED_NO_WINRUN (without win_run)
# NATIVE_NSCHED=1: src/neo/nsched.c instead (the scheduler without slices, docs/ARQ_NATIVA.md step 2)
SS=src/neo/neo_sched.c; [ -n "$NATIVE_NSCHED" ] && SS=src/neo/nsched.c
cc -O1 -w $NATIVE_SCHED_CFLAGS -I src/neo -c $SS -o $O/neo_sched.o
cc -O1 -w -c src/neo/upd4990a.c -o $O/upd4990a.o
cc -O1 -w $GDEF -c src/audio/snd_proto.c -o $O/snd_proto.o
cc $CF $LV $PS -DRECOMP_IRQCHECK -DNAT_FRAMEDUMP -c src/native/nat_nhw.c -o $O/nat_nhw.o
# the sound side: pulstar, the live Z80 (MAME's core on sm1 and 089-m1, the YM2610 model with its timers in the
# scheduler: tools/recomp/hwz80.c, nathost NATHOST_Z80; docs/AUDIO.md P1); NATIVE_PROTO=1, or kof98: nhw's protocol
# model src/audio/snd_proto.c
ZO=; ZD=
# Pulstar: the recompiled Z80 by default (the N64's sound side, with the abort hook, so the scheduler's lazy windows,
# flush and win_run run as there; hwz80.c's interpreter has no hook and never opens one); NATIVE_Z80_INTERP=1: hwz80.c
if [ $GAME = pulstar ] && [ -z "$NATIVE_Z80_RECOMP" ] && [ -z "$NATIVE_Z80_INTERP" ] && [ -f build/z80/gen/pulstar_z80.c ]; then
  NATIVE_Z80_RECOMP=build/z80/gen/pulstar_z80.c
fi
if [ $GAME != kof98 ] && [ -z "$NATIVE_PROTO" ]; then
  cc -O2 -w -c src/audio/ym2610.c -o $O/ym2610.o
  if [ -n "$NATIVE_Z80_RECOMP" ]; then
    # NATIVE_Z80_RECOMP=GEN.c: the cartridge's sound side instead, src/audio/snd_cpu.c with the m1 recompiled
    # (tools/recompz80.py, idle loop skip included) and sm1 through MAME's interpreter, behind tools/recomp/hwsnd.c
    cc -O2 -w $NATIVE_SCHED_CFLAGS -I src/audio -I src/z80 -c tools/recomp/hwsnd.c -o $O/hwsnd.o
    cc -O2 -w -I src/audio -I src/z80 '-DZ80_SYS_H="z80_rt.h"' -DZ80_GEN="\"$(realpath $NATIVE_Z80_RECOMP)\"" $NATIVE_SND_CFLAGS \
      -c src/audio/snd_cpu.c -o $O/snd_cpu.o
    ZO="$O/hwsnd.o $O/snd_cpu.o $O/ym2610.o"
  else
    cc -O2 -w -I src/z80 -c tools/recomp/hwz80.c -o $O/hwz80.o
    ZO="$O/hwz80.o $O/ym2610.o"
  fi
  ZD=-DNATHOST_Z80
  R=build/rom
  export NATHOST_SM1=$R/sm1.sm1 NATHOST_M1=$(ls $R/*-m1.m1) NATHOST_VROM=$(ls $R/*-v[0-9].v[0-9] | tr '\n' ':' | sed 's/:$//')
fi
# NATIVE_BANDS=1: also the bands the native renderer's beam guard would ask for (tools/recomp/nat_bands.c,
# docs/ARQ_NATIVA.md), on stdout
BO=; [ -n "$NATIVE_BANDS" ] && ZD="$ZD -DNAT_BANDS" && BO=tools/recomp/nat_bands.c
# NATIVE_PICS=PREFIX: also every frame's picture through src/lspc.c (tools/recomp/nat_pics.c), its CRC per frame into
# PREFIX.CAPTURE; NATIVE_PICS_MAME=PREFIX3: MAME's pictures in PREFIX3.CAPTURE (tools/pics_mame.py); NATIVE_PICS_REF=PREFIX2: compared with PREFIX2.CAPTURE (a previous run), any difference fails
if [ -n "$NATIVE_PICS" ]; then
  ZD="$ZD -DNAT_PICS"; BO="$BO tools/recomp/nat_pics.c src/lspc.c"
  cc -O1 -w $GDEF $LV $PS -DNHW_LSPC -I src -c src/native/nhw.c -o $O/nhw.o
fi
cc $CF $H $ZD $NATIVE_SCHED_CFLAGS -o $O/nathost tools/recomp/nathost.c src/native/p1state.c $BO $O/nat_nhw.o $O/$N.o $O/nhw.o $O/snd_proto.o $O/neo_sched.o \
  $O/upd4990a.o $ZO build/recomp/irqpoints.c -lm
inputs() { sed -n 's/.*KOF_INPUTS=\([^ ]*\).*/\1/p' build/cap/$1/run.sh | sed "s|\\\$PWD|build/cap/$1|"; }
# the power-on date (tools/check_nhw.sh): calendar.txt, else the fixed KOF_EPOCH of the capture's run.sh
calendar() {
  [ -f build/cap/$1/calendar.txt ] && return
  e=$(sed -n 's/.*KOF_EPOCH=\([0-9]*\).*/\1/p' build/cap/$1/run.sh | head -1)
  [ -n "$e" ] && TZ=UTC date -d @$e '+%Y %-m %-d %w %-H %-M %-S' | awk '{print $1, $2, $3, $4 + 1, $5, $6, $7}'
}
# tools/recomp/framediff.c (NATIVE_FD_C, NATIVE_FD_BOTH)
FD=./$O/framediff; FDC=python3\ tools/framediff.py
if [ -n "$NATIVE_FD_C$NATIVE_FD_BOTH" ]; then cc -O2 -w -o $FD tools/recomp/framediff.c; [ -n "$NATIVE_FD_C" ] && FDC=$FD; fi
fail=0
# disk guard: under 3 GB free where the host build writes, stop before running anything
disk_ok() {
  free=$(df -Pk $O | awk 'NR==2{print $4}')
  [ "$free" -ge 3145728 ] || { echo "check_native.sh: only $((free / 1024)) MB free under $O (3 GB needed): stopped" >&2; exit 2; }
}
for c in ${*:-$DEFCAPS}; do
  disk_ok
  cal=$(calendar $c)
  if [ ! -f build/cap/$c/calendar.txt ] && [ -z "$cal" ]; then echo "$c: power-on date unknown: not run"; fail=1; continue; fi
  rm -f $O/$c.nfd
  # the run's dump (NFD1: its frames' RAM and I/O, 7.5 GB for chain_game_s5) goes to framediff.py through a FIFO,
  # read as it is written; NATIVE_KEEP=1 writes the file instead (for framediff.py compare --all)
  # NATIVE_NODIFF=1: no dump at all (/dev/null) and no framediff: nathost's own checks only (registers at every
  # interrupt, I/O offsets)
  dump=$O/$c.nfd; [ -n "$NATIVE_NODIFF" ] && dump=/dev/null
  if [ -z "$NATIVE_KEEP" ] && [ -z "$NATIVE_NODIFF" ]; then
    mkfifo $O/$c.nfd
    if [ -n "$NATIVE_FD_BOTH" ]; then
      # NATIVE_FD_BOTH=1: the dump through tee to both framediff.py and tools/recomp/framediff.c; their outputs
      # must be the same byte for byte (else the run fails: "framediff.c differs")
      mkfifo $O/$c.p1 $O/$c.p2
      { python3 tools/framediff.py compare build/cap/$c $O/$c.p1 > $O/$c.fdout 2>&1 || true; } &
      { $FD compare build/cap/$c $O/$c.p2 > $O/$c.fdc 2>&1 || true; } &
      { tee $O/$c.p2 < $O/$c.nfd > $O/$c.p1; wait; } &
      fdp=$!
    else
      # NATIVE_FD_C=1: tools/recomp/framediff.c instead of framediff.py (the same output; the Python one takes hours
      # for a late window, every access since power-on parsed in Python)
      # (NATIVE_CAD=1 with it: the run's logic cadence table build/cad/CAP.nfd too, for tools/pul_cadence.sh NFD_TABLES=1)
      { FRAMEDIFF_CAD=${NATIVE_CAD:+build/cad/$c.nfd} $FDC compare build/cap/$c $O/$c.nfd > $O/$c.fdout 2>&1 || true; } &
      fdp=$!
    fi
  fi
  # (a run that stops before the capture's last interrupt, an exception or STOP of the native code included, or with
  # I/O offsets other than nhw_access_at's: nathost's status 1; the frames compared are then fewer, so it fails here
  # whatever the comparison of those says)
  # a window capture (its run.sh's KOF_FIRST > 1, e.g. chain_vs2p): its interrupt 0 is found in the run by MAME's
  # totalcycles at it (the first IN line) and the watchdog resets before it (the RESET lines before that line)
  fc=; fr=
  if [ "$(sed -n 's/.*KOF_FIRST=\([0-9]*\).*/\1/p' build/cap/$c/run.sh | head -1)" -gt 1 ] 2>/dev/null; then
    # (debug.log, or a compressed capture's debug.log.xz read as a stream up to that line)
    dl() { if [ -f build/cap/$c/debug.log ]; then cat build/cap/$c/debug.log; else xz -dc build/cap/$c/debug.log.xz; fi; }
    fc=$(dl | grep -m1 '^IN n=0 ' | sed 's/.* cyc=//')
    fr=$(dl | awk '/^IN n=0 /{exit} /^RESET /{r++} END{print r+0}')
  fi
  # the DIP switches of the capture's MAME cfg (run.sh writes them there): the DSW port byte, 0xff with each :DSW
  # port entry's mask bits set to its value (chain_vs2p_fp_*: SW:7, Free Play, 0xbf)
  dsw=$(sed -n 's/.*<port tag=":DSW" [^>]*mask="\([0-9]*\)"[^>]* value="\([0-9]*\)".*/\1 \2/p' build/cap/$c/cfg/$GAME.cfg 2>/dev/null |
    { d=255; while read m v; do d=$(( (d & ~m) | v )); done; printf %02x $d; })
  st=0
  # a compressed capture (tools/cap_compact.py: e_chunks/, debug.log.xz; read in place by tools/capfiles.py): its
  # interrupt count from compact.log, as the unpacked e-files give it to nathost
  # MAME's registers at each interrupt (the capture's IN lines; nathost NATHOST_REGS): any difference fails the run
  if [ -f build/cap/$c/debug.log ]; then grep -a '^IN n=' build/cap/$c/debug.log; else xz -dc build/cap/$c/debug.log.xz | grep -a '^IN n='; fi > $O/$c.regs
  export NATHOST_REGS=$O/$c.regs
  nl=; [ -f build/cap/$c/e0001_ram.bin ] || nl=$(( $(python3 tools/capfiles.py count build/cap/$c) - 1 ))
  [ -n "$NATIVE_LAST" ] && nl=$NATIVE_LAST   # (NATIVE_LAST=N: only up to interrupt N)
  NATHOST_TRACE=${NATIVE_TRACE:+$NATIVE_TRACE/$c.jsonl} NATHOST_TRACE_COUNTS=${NATIVE_TRACE:+$NATIVE_TRACE/$c.counts} NATHOST_BUSSTAT=${NATIVE_BUSSTAT:+$NATIVE_BUSSTAT.$c} NATHOST_PICS=${NATIVE_PICS:+$NATIVE_PICS.$c} NATHOST_PICS_REF=${NATIVE_PICS_REF:+$NATIVE_PICS_REF.$c} NATHOST_PICS_MAME=${NATIVE_PICS_MAME:+$NATIVE_PICS_MAME.$c} NATHOST_LAST=$nl NATHOST_DSW=$dsw NATHOST_FIRST_CYC=$fc NATHOST_FIRST_RESETS=$fr NATHOST_HOT=${NATIVE_HOT:+$NATIVE_HOT.$c} NATHOST_CALENDAR="$cal" NATHOST_INPUTS=$(inputs $c) ./$O/nathost build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c $dump || st=1
  if [ -n "$NATIVE_NODIFF" ]; then ra="$c: framediff not run (NATIVE_NODIFF)"
  elif [ -n "$NATIVE_KEEP" ]; then ra=$(python3 tools/framediff.py compare build/cap/$c $O/$c.nfd || true)
  else
    # (a run that never opened the FIFO: an empty writer lets framediff.py see the end; it fails on the header)
    timeout 5 sh -c ": > $O/$c.nfd" 2>/dev/null || true
    wait $fdp; wait
    if [ -n "$NATIVE_FD_BOTH" ]; then
      if cmp -s $O/$c.fdout $O/$c.fdc; then echo "$c: framediff.c gives framediff.py's output byte for byte"
      else echo "$c: framediff.c differs from framediff.py:"; diff $O/$c.fdout $O/$c.fdc | head -20; fail=1; fi
      rm -f $O/$c.fdc $O/$c.p1 $O/$c.p2
    fi
    ra=$(cat $O/$c.fdout); rm -f $O/$c.fdout
  fi
  r=$(echo "$ra" | tail -1)
  if [ $st != 0 ]; then [ -n "$NATIVE_NODIFF" ] || echo "$ra" | tail -5; echo "$c: FAILED (nathost: the run stopped before the capture's end, I/O offsets differ, or registers differ at an interrupt)"; fail=1
  elif [ -n "$NATIVE_NODIFF" ]; then echo "$c: nathost OK (registers, I/O offsets; frames not compared)"
  elif echo "$r" | grep -q "EQUAL BY FRAME"; then echo "$r"
  else echo "$ra"; fail=1; fi   # (a difference: framediff's first frame of each kind)
  # (NATIVE_KEEP=1: the file is kept, for framediff.py compare --all; else the FIFO goes)
  [ -n "$NATIVE_KEEP" ] || rm -f $O/$c.nfd; rm -f $O/$c.regs
done
exit $fail
