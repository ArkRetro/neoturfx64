#!/bin/sh
# tools/cov_host.sh: builds tools/recomp/covhost.c (docs/COVERAGE.md) and runs it on a tools/cov_run.sh run.
#   tools/cov_host.sh DIR [END]      -> DIR/interp.txt (the PCs the fallback interpreter ran, by frame)
# NAT_ROOT (default: this tree): the tree whose native code is measured (its src/, tools/recomp/,
# build/native/kof98_native.c, build/recomp/irqpoints.c), e.g. lane A's worktree for its current code; only read.
# KOF_BIOS_FILE: the BIOS image when DIR/bios (tools/cov_run.sh) names another BIOS than euro (the file of
# neogeo.zip, e.g. uni-bios_4_0.rom for unibios40; default NR/build/rom/sp-s2.sp1).
# The DIP switches: DIR/dsw (tools/cov_run.sh KOF_DSW), else all off.
# INIT: a power-on capture with init_ram.bin / init_sram.bin (default NAT_ROOT/build/cap/chain_play).
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
NR=$(cd "${NAT_ROOT:-$ROOT}" && pwd)
D=$1; [ -n "$D" ] || { echo "usage: cov_host.sh DIR [END]"; exit 2; }
O=$ROOT/build/cov/host; mkdir -p $O
CF="-O1 -w -DM68K_BUS32 -I $NR/src -I $NR/tools/recomp"
S=$(echo "$NR" | md5sum | cut -c1-8)
NAT=$NR/build/native/kof98_native.c
if [ ! -f $O/nat_$S.o ] || [ $NAT -nt $O/nat_$S.o ] || [ $NR/tools/recomp/native_rt.h -nt $O/nat_$S.o ]; then
  cc $CF -DRECOMP_IRQCHECK -DNATIVE -DNAT_NHW -DNAT_FRAMEDUMP -c $NAT -o $O/nat_$S.o
fi
cc -O1 -w -I $NR/src -c $NR/src/native/nhw.c -o $O/nhw_$S.o
cc -O1 -w -c $NR/src/neo/neo_sched.c -o $O/sched_$S.o
cc -O1 -w -c $NR/src/neo/upd4990a.c -o $O/rtc_$S.o
cc -O1 -w -c $NR/src/audio/snd_proto.c -o $O/snd_$S.o
# the fallback interpreter's opcode fetch goes through covhost's neo_code_word
cc $CF -DRECOMP_IRQCHECK -DNAT_FRAMEDUMP -Dneo_code_word=nat_nhw_code_word -c $NR/src/native/nat_nhw.c -o $O/nhwglue_$S.o
cc $CF -o $O/covhost_$S $ROOT/tools/recomp/covhost.c $O/nhwglue_$S.o $O/nat_$S.o $O/nhw_$S.o $O/snd_$S.o \
  $O/sched_$S.o $O/rtc_$S.o $NR/build/recomp/irqpoints.c -lm
BF=$NR/build/rom/sp-s2.sp1
if [ -f $D/bios ]; then BF=${KOF_BIOS_FILE:?"$D/bios: set KOF_BIOS_FILE"}; fi
END=${2:-$(sed -n 's/.*KOF COV END frame=\([0-9]*\).*/\1/p' $D/drive.log | tail -1)}
# the fixed power-on date of tools/cov_run.sh (KOF_EPOCH, as tools/check_native.sh calendar)
E=${KOF_EPOCH:-1796539434}
CAL=$(TZ=UTC date -d @$E '+%Y %-m %-d %w %-H %-M %-S' | awk '{print $1, $2, $3, $4 + 1, $5, $6, $7}')
COV_DSW=$(cat $D/dsw 2>/dev/null || echo ff) COV_CALENDAR="$CAL" COV_INPUTS=$D/inputs.txt $O/covhost_$S $NR/build/prog/p68k.bin $BF \
  ${INIT:-$NR/build/cap/chain_play} $END $D/interp.txt
