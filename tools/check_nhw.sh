#!/bin/sh
# tools/check_nhw.sh: src/native/nhw.c (lane B, docs/PLAN_NATIVO.md N2) on the chained bench, every hardware
# answer nhw's (tools/recomp/nhwchain.c), then tools/framediff.py compare of each run's per-frame dump against
# the capture. Needs what tools/check_chain.sh builds into $W (kof98_recomp.c, irqpoints.c) and the captures.
#   tools/check_nhw.sh [CAPTURE...]     (default: chain_live chain_live7300 chain_play)
set -e
W=${W:-build/recomp}
RC=${RC:-"-DRECOMP_CHAIN_HOST -foptimize-sibling-calls"}
O=build/nhw; mkdir -p $O
B32=-DM68K_BUS32
REF="-DNEO=NEO_REF -Dmr8=ref_mr8 -Dmr16=ref_mr16 -Dmw8=ref_mw8 -Dmw16=ref_mw16 -Dmr32=ref_mr32 -Dmw32=ref_mw32 -Dneo_hw_take_irq=ref_take_irq -Dneo_hw_reset=ref_reset -Dneo_hw_init=ref_init -Drecomp_irq_poll=ref_irq_poll -Dm68k_mask_changed=ref_mask_changed"
cc -O1 -w -DRECOMP_IRQCHECK -I tools/recomp $B32 $REF -c src/neo/neo_hw.c -o $O/neo_hw_ref.o
cc -O1 -w -c src/neo/neo_sched.c -o $O/neo_sched.o
cc -O1 -w -c src/neo/upd4990a.c -o $O/upd4990a.o
cc -O1 -w -c src/audio/snd_proto.c -o $O/snd_proto.o
cc -O1 -Wall -Wextra -DNEO=NHW_S -I src -c src/native/nhw.c -o $O/nhw.o
# nhw with its own scheduler model, uPD4990A and sound protocol model: only nhw's names stay global
ld -r -o $O/nhw_all0.o $O/nhw.o $O/neo_sched.o $O/upd4990a.o $O/snd_proto.o
KEEP="NHW_S nhw_r8 nhw_r16 nhw_w8 nhw_w16 nhw_bank nhw_bios_vectors nhw_cyc nhw_seen nhw_irq_at nhw_irq_take nhw_access_at nhw_code_word nhw_mask_changed nhw_init nhw_set_inputs nhw_frame_log nhw_frame_state nhw_unmapped nhw_unmodelled sndp_nmis sndp_unmodelled sndp_undetermined"
objcopy $(for k in $KEEP; do printf -- "-G %s " $k; done) $O/nhw_all0.o $O/nhw_all.o
cc -O1 -w -DRECOMP_IRQCHECK -I tools/recomp -I src $B32 -DNEO=NEO_REF -c tools/recomp/nhwchain.c -o $O/nhwchain.o
GLUE="-DNEO=NEO_REF -Dneo_bus_mr8=glue_mr8 -Dneo_bus_mr16=glue_mr16 -Dneo_bus_mw8=glue_mw8 -Dneo_bus_mw16=glue_mw16 -Dneo_bus_mr32=glue_mr32 -Dneo_bus_mw32=glue_mw32 -Dneo_hw_take_irq=glue_take_irq -Dneo_hw_reset=glue_reset -Dneo_hw_init=glue_init -Dneo_hw_frame_log=glue_frame_log"
# hwchain's HWCHAIN_Z80 side is not used here (the reply is snd_proto's, in nhw): stubs for its symbols
cat > $O/noz80.c <<'C'
#include <stdint.h>
uint8_t hwz80_reply; uint32_t hwz80_unmodelled; uint64_t hwz80_trace_lo, hwz80_trace_hi; uint64_t hwz80_cycle(void) { return 0; }
void (*hwz80_io)(int, uint16_t, uint8_t, uint64_t); void (*hwz80_int)(char, uint64_t);
void hwz80_init(const uint8_t *a, const uint8_t *b, uint8_t (*c)(uint32_t)) { (void)a; (void)b; (void)c; }
void hwz80_latch(uint32_t b) { (void)b; } void hwz80_audio_rom(uint32_t c) { (void)c; } void hwz80_reset(uint32_t x) { (void)x; }
C
cc -O1 -w -c $O/noz80.c -o $O/noz80.o
[ $O/kof98_recomp.o -nt $W/kof98_recomp.c ] || cc -O1 $RC -w -DRECOMP_IRQCHECK $B32 -I tools/recomp $GLUE -c $W/kof98_recomp.c -o $O/kof98_recomp.o
[ $O/irqpoints.o -nt $W/irqpoints.c ] || cc -O1 -w -c $W/irqpoints.c -o $O/irqpoints.o
cc -O1 $RC -w -DRECOMP_IRQCHECK $B32 -I tools/recomp $GLUE -o $O/nhwchain tools/recomp/hwchain.c $O/kof98_recomp.o $O/irqpoints.o \
  $O/nhwchain.o $O/nhw_all.o $O/neo_hw_ref.o $O/neo_sched.o $O/upd4990a.o $O/noz80.o -lm
inputs() { i=$(sed -n 's/.*KOF_INPUTS=\([^ ]*\).*/\1/p' build/cap/$1/run.sh | sed "s|\\\$PWD|build/cap/$1|"); echo ${i:-/dev/null}; }
# the power-on date MAME gave the uPD4990A: calendar.txt ("YEAR MONTH DAY DOW HOUR MIN SEC", DOW 1 = Sunday), or
# the fixed KOF_EPOCH of the capture's run.sh (tools/mame/fixtime.c; MAME's local time, the captures' TZ UTC)
calendar() {
  if [ -f build/cap/$1/calendar.txt ]; then cat build/cap/$1/calendar.txt; return; fi
  e=$(sed -n 's/.*KOF_EPOCH=\([0-9]*\).*/\1/p' build/cap/$1/run.sh | head -1)
  [ -n "$e" ] && TZ=UTC date -d @$e '+%Y %-m %-d %w %-H %-M %-S' | awk '{print $1, $2, $3, $4 + 1, $5, $6, $7}'
}
fail=0
for c in ${*:-chain_live chain_live7300 chain_play}; do
  cal=$(calendar $c)
  [ -n "$cal" ] || { echo "$c: power-on date unknown (no calendar.txt, no KOF_EPOCH): not run"; fail=1; continue; }
  v=; [ -f build/cap/$c/frames.txt ] && v="HWCHAIN_VIDEO=build/cap/$c"
  rm -f $O/$c.nfd
  env $v HWCHAIN_CALENDAR="$cal" HWCHAIN_INPUTS=$(inputs $c) HWCHAIN_FRAMEDUMP=$O/$c.nfd \
    ./$O/nhwchain build/prog/p68k.bin build/rom/sp-s2.sp1 build/cap/$c > $O/$c.out 2>&1 || fail=1
  grep -E "^nhw:|frames handed over|IDENTICAL|FAIL" $O/$c.out
  python3 tools/framediff.py compare build/cap/$c $O/$c.nfd | tail -1
  python3 tools/framediff.py compare build/cap/$c $O/$c.nfd | tail -1 | grep -q "EQUAL BY FRAME" || fail=1
done
exit $fail
