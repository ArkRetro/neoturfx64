#!/bin/sh
# Chained CPU check (docs/CPU.md, "Temporizacion"): the recompiled code runs
# on its own through a whole MAME capture made by tools/mame/capture_chain.lua;
# the bench decides when every vertical-blank interrupt and the watchdog reset
# happen and must match MAME at every interrupt (registers, totalcycles, RAM,
# backup RAM, vectors, bank) and in every I/O access.
#   MAME_SRC: MAME 0.264 source tree (the 68000 microcode gives the
#             interrupt sampling points); default below.
# Captures (build/cap/, never in git), e.g. build/cap/chain2:
#   KOF_FIRST=2 KOF_COUNT=2000 KOF_END_FRAME=1300 (power-on, BIOS, watchdog
#   reset at frame 291, attract), see build/cap/chain2/run.sh;
#   chain_cmb: the same to frame 3300 with tools/inputs_combat.py inputs;
#   chain_pon, chain_pon_cmb: the same two with KOF_FIRST=1 (from power-on,
#   for the hardware-layer bench tools/recomp/hwchain.c);
#   chain_pv, chain_pv_cmb: the same two through
#   tools/mame/capture_chain_video.lua with KOF_CAPTURE_FRAMES, which adds
#   lane B's video frames of the same run; hwchain then also checks every
#   frame the hardware layer hands over (HWCHAIN_VIDEO);
#   chain_live: lane B's power-on capture with no controls to frame 6000
#   (attract and its demos; reproduced by its run.sh). Its IRQ1s that MAME's
#   68000 saw one cycle early come from the capture (vbl_early.txt, made
#   here by tools/vbl_early.py when missing; docs/CPU.md section 5).
# PC traces for the code to translate (tools/run_trace.sh): tr_attract,
# tr_combat (these two also say which code is hot) and, when present, tr_live
# (run_trace.sh build/cap/tr_live 6000 with no nvram: the run of chain_live),
# only for the code it reaches.
set -e
cd "$(dirname "$0")/.."
MAME_SRC=${MAME_SRC:-/home/user/ws-anim-tools/mame0264}
W=build/recomp
# direct chunk-to-chunk chaining on the host too (tail calls; recomp68k.py CHAIN)
RC="-DRECOMP_CHAIN_HOST -foptimize-sibling-calls"
mkdir -p $W
# MAME 0.264's interrupt and access points: in git (tools/recomp/mame0264, Makefile IRQPOINTS_MD5); made again from
# MAME's tree when there is one, and then they must be the same
if [ -d "$MAME_SRC/src/devices/cpu/m68000" ]; then
  python3 tools/m68k_mame_irq.py "$MAME_SRC" > $W/m68k_irqpoints.py
  python3 tools/m68k_irqtable.py $W/m68k_irqpoints.py $W/irqpoints.c
  for f in m68k_irqpoints.py irqpoints.c; do
    cmp -s $W/$f tools/recomp/mame0264/$f || { echo "check_chain.sh: $W/$f differs from tools/recomp/mame0264/$f"; exit 1; }
  done
else
  cp tools/recomp/mame0264/m68k_irqpoints.py tools/recomp/mame0264/irqpoints.c $W/
fi
TRACES="build/cap/tr_attract/pcs.jsonl build/cap/tr_combat/pcs.jsonl"
[ -f build/cap/tr_live/pcs.jsonl ] && TRACES="$TRACES --cover build/cap/tr_live/pcs.jsonl"
# tr_live7400 (run_trace.sh build/cap/tr_live7400 7400): the same to frame
# 7400, run on another date (MAME's clock): BIOS calendar code tr_live lacks
[ -f build/cap/tr_live7400/pcs.jsonl ] && TRACES="$TRACES --cover build/cap/tr_live7400/pcs.jsonl"
# tr_live14000 (LD_PRELOAD=build/fixtime.so KOF_EPOCH=1796539434
# run_trace.sh build/cap/tr_live14000 14000): the attract past frame 10166,
# where kof98.z64 met untranslated code (0x0925ee); 2588 PCs tr_live7400 lacks
[ -f build/cap/tr_live14000/pcs.jsonl ] && TRACES="$TRACES --cover build/cap/tr_live14000/pcs.jsonl"
# tr_kyo_iori (lane C, run_trace.sh with its chain_kyo_iori inputs and the
# fixed MAME date of tools/mame/fixtime.c): round 1 of Kyo vs Iori, also for
# the hot code (with it only as coverage, its steady combat loaded 7.2
# overlays per interrupt; as a hot source 0.11, for 690 more resident
# instructions)
[ -f build/cap/tr_kyo_iori/pcs.jsonl ] && TRACES="build/cap/tr_kyo_iori/pcs.jsonl $TRACES"
# tr_play (LD_PRELOAD=build/fixtime.so KOF_EPOCH=1796539434 run_trace.sh
# build/cap/tr_play 11000 build/cap/tr_play/inputs.txt, inputs from
# tools/inputs_play.py): lane B's playtest with the pad (Kyo/Benimaru/Daimon
# vs King/Chizuru/Mai, rounds 1 and 2), also for the hot code
[ -f build/cap/tr_play/pcs.jsonl ] && TRACES="build/cap/tr_play/pcs.jsonl $TRACES"
# tr_play2 (the same with tools/inputs_play2.py, 9000 frames: Terry/Andy/Joe
# vs King's team, 1P against 2P): coverage
[ -f build/cap/tr_play2/pcs.jsonl ] && TRACES="$TRACES --cover build/cap/tr_play2/pcs.jsonl"
# beyond the traces: the code reached from long immediates and absolute
# operands (recomp68k.py --static; STATIC= turns it off)
STATIC=${STATIC---static}
python3 tools/recomp68k.py --image build/prog/p68k.bin --bios build/rom/sp-s2.sp1 \
  --trace $TRACES --seeds a3da,a494 $STATIC --out $W/kof98_recomp.c ${RECOMP_HOT:+--hot $RECOMP_HOT}
cc -O1 $RC -w -DRECOMP_IRQCHECK -I tools/recomp -o $W/chain tools/recomp/chain.c $W/kof98_recomp.c $W/irqpoints.c
# the long accesses in one call, as on the N64 (m68k_rt.h M68K_BUS32): the
# hardware layer's and the generated code's (hwchain.c checks the logged
# ones word by word); the overlay builds below keep the two word calls
B32=-DM68K_BUS32
BUS="-Dmr8=neo_bus_mr8 -Dmr16=neo_bus_mr16 -Dmw8=neo_bus_mw8 -Dmw16=neo_bus_mw16 $B32 -Dmr32=neo_bus_mr32 -Dmw32=neo_bus_mw32"
cc -O1 -w -DRECOMP_IRQCHECK -I tools/recomp $BUS -c src/neo/neo_hw.c -o $W/neo_hw1.o
cc -O1 -w -c src/neo/neo_sched.c -o $W/neo_sched.o
cc -O1 -w -c src/neo/upd4990a.c -o $W/upd4990a.o
# the live sound side for HWCHAIN_Z80 (tools/recomp/hwz80.c, lane C's Z80 core and YM2610 model)
cc -O2 -w -I src/z80 -c tools/recomp/hwz80.c -o $W/hwz80.o
cc -O2 -w -c src/audio/ym2610.c -o $W/ym2610.o
ld -r -o $W/neo_hw.o $W/neo_hw1.o $W/neo_sched.o $W/upd4990a.o $W/hwz80.o $W/ym2610.o
cc -O1 $RC -w -DRECOMP_IRQCHECK $B32 -I tools/recomp -o $W/hwchain tools/recomp/hwchain.c $W/kof98_recomp.c $W/irqpoints.c $W/neo_hw.o -lm
fail=0
# replayed I/O, from the capture's first interrupt
for c in ${CHAIN_CAPTURES:-chain2 chain_cmb}; do
  [ -d build/cap/$c ] || continue
  ./$W/chain build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c 0 100000 || fail=1
done
# the controls each capture was run with (none: /dev/null), for the check of
# the composed input ports
inputs() { i=$(sed -n 's/.*KOF_INPUTS=\([^ ]*\).*/\1/p' build/cap/$1/run.sh | sed "s|\\\$PWD|build/cap/$1|"); echo ${i:-/dev/null}; }
# hardware layer src/neo/, from power-on (captures with KOF_FIRST=1)
for c in ${HW_CAPTURES:-chain_pon chain_pon_cmb}; do
  [ -d build/cap/$c ] || continue
  HWCHAIN_INPUTS=$(inputs $c) ./$W/hwchain build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c || fail=1
done
# the same with the frames handed over to lane B's renderer
HWV=${HWV_CAPTURES:-chain_pv chain_pv_cmb chain_live chain_kyo_iori chain_play}
for c in $HWV; do
  [ -f build/cap/$c/frames.txt ] || continue
  [ -f build/cap/$c/vbl_early.txt ] || python3 tools/vbl_early.py ./$W/hwchain build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c $(inputs $c) || fail=1
  HWCHAIN_INPUTS=$(inputs $c) HWCHAIN_VIDEO=build/cap/$c ./$W/hwchain build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c || fail=1
done
# the same with the live sound side from power-on (HWCHAIN_Z80: the Z80 and
# the YM2610 run by the scheduler, the replies the 68000 reads are the
# model's); with no controls, every Z80 I/O access is also checked against
# lane C's power-on capture (Z80IO_LOG) while it lasts
Z80IO_LOG=${Z80IO_LOG:-../kof-c/build/z80/io_boot/z80io_boot.log}
for c in $HWV; do
  [ -f build/cap/$c/frames.txt ] && [ -f build/rom/sm1.sm1 ] || continue
  log=; [ "$(inputs $c)" = /dev/null ] && [ -f "$Z80IO_LOG" ] && log=$Z80IO_LOG
  HWCHAIN_Z80=1 HWCHAIN_Z80_LOG=$log HWCHAIN_INPUTS=$(inputs $c) HWCHAIN_VIDEO=build/cap/$c ./$W/hwchain build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c || fail=1
done
# with the uPD4990A model (src/neo/upd4990a.c) in place of the captured
# calendar bits, for the captures whose power-on date is known (calendar.txt:
# "YEAR MONTH DAY DOW HOUR MIN SEC", DOW 1 = Sunday; MAME takes it from the
# host clock): every low-byte read of 0x320000 must give MAME's bits 7-6.
# chain_live7300: run.sh of chain_live to frame 7300 (code in work RAM at
# 0x10045a from frame 6072 on)
for c in ${CAL_CAPTURES:-chain_live chain_live7300}; do
  [ -f build/cap/$c/calendar.txt ] && [ -f build/rom/sm1.sm1 ] || continue
  HWCHAIN_Z80=1 HWCHAIN_CALENDAR="$(cat build/cap/$c/calendar.txt)" HWCHAIN_INPUTS=$(inputs $c) ./$W/hwchain build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c || fail=1
done
# the same on lane C's snd_cpu (src/audio/snd_cpu.c: the recompiled sm1 and
# m1 code; sm1 through the interpreter, tools/recomp/hwsnd.c) when the tree has its interleaver API
# (snd_run_slice) and the generated Z80 code is there (SND_GEN: kof98_z80.c
# from tools/recompz80.py, never in git)
SND_GEN=${SND_GEN:-../kof-c/build/z80/gen}
if grep -q snd_run_slice src/audio/snd_cpu.h 2>/dev/null && [ -f $SND_GEN/kof98_z80.c ]; then
  G=$(realpath $SND_GEN)
  cc -O2 -w -I src/audio -I src/z80 -c tools/recomp/hwsnd.c -o $W/hwsnd.o
  cc -O2 -w -I src/audio -I src/z80 '-DZ80_SYS_H="z80_rt.h"' -DZ80_GEN="\"$G/kof98_z80.c\"" -c src/audio/snd_cpu.c -o $W/snd_cpu.o
  ld -r -o $W/neo_hw_snd.o $W/neo_hw1.o $W/neo_sched.o $W/upd4990a.o $W/hwsnd.o $W/snd_cpu.o $W/ym2610.o
  cc -O1 $RC -w -DRECOMP_IRQCHECK $B32 -I tools/recomp -o $W/hwchain_snd tools/recomp/hwchain.c $W/kof98_recomp.c $W/irqpoints.c $W/neo_hw_snd.o -lm
  for c in $HWV; do
    [ -f build/cap/$c/frames.txt ] && [ -f build/rom/sm1.sm1 ] || continue
    log=; [ "$(inputs $c)" = /dev/null ] && [ -f "$Z80IO_LOG" ] && log=$Z80IO_LOG
    HWCHAIN_Z80=1 HWCHAIN_Z80_LOG=$log HWCHAIN_INPUTS=$(inputs $c) HWCHAIN_VIDEO=build/cap/$c ./$W/hwchain_snd build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c || fail=1
  done
  # the Z80 run lazily (sched_lazy, docs/CPU.md 8): the same checks, and
  # every Z80 I/O access and interrupt at the same cycle as with a run per
  # slice; the calendar captures (chain_live7300) with the uPD4990A model
  for c in $HWV ${CAL_CAPTURES:-chain_live chain_live7300}; do
    [ -f build/rom/sm1.sm1 ] && [ -d build/cap/$c ] || continue
    cal=; [ -f build/cap/$c/calendar.txt ] && cal="$(cat build/cap/$c/calendar.txt)"
    case " $HWV " in *" $c "*) [ -f build/cap/$c/frames.txt ] || continue; cal=;; *) [ -n "$cal" ] || continue;; esac
    for L in 0 1; do
      HWCHAIN_LAZY=$L HWCHAIN_Z80=1 HWCHAIN_Z80_WINDOW=0,999999999999 HWCHAIN_Z80_IOPRINT=1 HWCHAIN_Z80_INTS=1 HWCHAIN_CALENDAR="$cal" HWCHAIN_INPUTS=$(inputs $c) \
        ./$W/hwchain_snd build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c > $W/lazy$L.out 2> $W/lazy$L.z80 || fail=1
    done
    grep -E 'Z80 runs|IDENTICAL|FAIL' $W/lazy1.out
    if cmp -s $W/lazy0.z80 $W/lazy1.z80; then echo "build/cap/$c: lazy Z80: $(wc -l < $W/lazy1.z80) Z80 I/O accesses and interrupts at the same cycles as with a run per slice"
    else echo "build/cap/$c: lazy Z80: Z80 I/O or interrupts DIFFERENT from a run per slice"; fail=1; fi
  done
fi
# the 68000 interpreter (tools/recomp/m68k_interp.h): the code built from the
# seeds only (the BIOS reset path, some 1700 instructions), everything else
# interpreted; the run must be the same run
python3 tools/recomp68k.py --image build/prog/p68k.bin --bios build/rom/sp-s2.sp1 \
  --seeds a3da,a494 --out $W/kof98_min.c > /dev/null
cc -O1 $RC -w -DRECOMP_IRQCHECK $B32 -I tools/recomp -o $W/hwchain_min tools/recomp/hwchain.c $W/kof98_min.c $W/irqpoints.c $W/neo_hw.o -lm
for c in ${INTERP_CAPTURES:-chain_pv_cmb chain_live7300 chain_kyo_iori}; do
  [ -f build/cap/$c/run.sh ] || continue
  cal=; [ -f build/cap/$c/calendar.txt ] && [ -f build/rom/sm1.sm1 ] && cal="$(cat build/cap/$c/calendar.txt)"
  HWCHAIN_Z80=${cal:+1} HWCHAIN_CALENDAR="$cal" HWCHAIN_INPUTS=$(inputs $c) ./$W/hwchain_min build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c > $W/min.out 2>&1 || fail=1
  grep -E 'interpreter|IDENTICAL|FAIL|MISMATCH|stopped' $W/min.out | sed 's/^/seeds-only code: /'
done
# with RECOMP_HOT: the same code split for the N64 cartridge (main program and
# cold-chunk overlays, build/recomp_ovl/, which the Makefile builds from),
# every group linked in (tools/recomp/ovl_host.c)
# The overlay groups and windows come from a host profile of chain_pv,
# chain_pv_cmb, chain_live and chain_kyo_iori (the PCs run per interrupt, HWCHAIN_PROFILE,
# build/prof/):
# the cold code of the steady combat (from interrupt 1800) gets windows of its
# own. RECOMP_OVL_WINDOWS must equal the Makefile's CPU_OVL_WINDOWS.
# the steady part of each capture (overlay loads are reported from there);
# only chain_pv_cmb's goes to the profile as the part that gets windows of
# its own (with chain_kyo_iori's too, the two combats fight for the windows:
# 0.030 and 0.117 loads per interrupt instead of 0.003 and 0.051)
steady() { case $1 in chain_pv_cmb) echo 1800;; chain_kyo_iori) echo 2200;; chain_play) echo 3600;; *) echo 400;; esac; }
if [ -n "$RECOMP_HOT" ]; then
  O=build/recomp_ovl P=build/prof
  mkdir -p $O/obj $P
  cc -O1 $RC -w -DRECOMP_IRQCHECK $B32 -DRECOMP_PROFILE -I tools/recomp -o $P/hwchain_prof tools/recomp/hwchain.c $W/kof98_recomp.c $W/irqpoints.c $W/neo_hw.o -lm
  PROF=
  for c in chain_pv chain_pv_cmb chain_live chain_kyo_iori chain_play; do
    [ -f build/cap/$c/frames.txt ] || continue
    HWCHAIN_INPUTS=$(inputs $c) HWCHAIN_PROFILE=$P/$c.jsonl ./$P/hwchain_prof build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c > /dev/null || fail=1
    if [ $c = chain_pv_cmb ]; then PROF="$PROF $P/$c.jsonl:1800"; else PROF="$PROF $P/$c.jsonl"; fi
  done
  python3 tools/recomp68k.py --image build/prog/p68k.bin --bios build/rom/sp-s2.sp1 \
    --trace $TRACES --seeds a3da,a494 $STATIC --out $O/kof98_main.c \
    --hot $RECOMP_HOT --ovl-dir $O/ovl --ovl-insns ${RECOMP_OVL_INSNS:-300} --ovl-windows ${RECOMP_OVL_WINDOWS:-16} \
    --profile ${RECOMP_OVL_PROFILE:-$PROF}
  for f in $O/ovl/ovl_*.c; do cc -O1 -w -DRECOMP_IRQCHECK -I tools/recomp -c $f -o $O/obj/$(basename $f .c).o; done
  cc -O1 -w -DRECOMP_IRQCHECK -I tools/recomp -I $O/ovl -c tools/recomp/ovl_host.c -o $O/ovl_host.o
  cc -O1 $RC -w -DRECOMP_IRQCHECK -I tools/recomp -c $O/kof98_main.c -o $O/main.o
  n=$(ls $O/ovl/ovl_*.c | wc -l)
  cc -O1 -w -o $O/chain tools/recomp/chain.c $O/main.o $(for g in $(seq 0 $((n - 1))); do printf '%s/obj/ovl_%03d.o ' $O $g; done) $O/ovl_host.o $W/irqpoints.c -I tools/recomp -DRECOMP_IRQCHECK
  cc -O1 -w -o $O/hwchain tools/recomp/hwchain.c $O/main.o $(for g in $(seq 0 $((n - 1))); do printf '%s/obj/ovl_%03d.o ' $O $g; done) $O/ovl_host.o $W/irqpoints.c $W/neo_hw.o -lm -I tools/recomp -DRECOMP_IRQCHECK
  echo "overlays: $n groups"
  for c in ${CHAIN_CAPTURES:-chain2 chain_cmb}; do
    [ -d build/cap/$c ] || continue
    ./$O/chain build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c 0 100000 || fail=1
  done
  for c in $HWV; do
    [ -f build/cap/$c/frames.txt ] || continue
    OVL_STEADY=$(steady $c) HWCHAIN_INPUTS=$(inputs $c) HWCHAIN_VIDEO=build/cap/$c ./$O/hwchain build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c || fail=1
  done
fi
exit $fail
