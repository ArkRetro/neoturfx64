#!/bin/sh
# build/native/boot_blocks.h (Makefile, kof98-native.z64's src/kof_main.c KOF_BOOT_BLOCKS): the sprite blocks of the
# BIOS's first picture, from the user's ROM: the native code (build/native/kof98_native.c) on nhw from power-on to
# the first interrupt on the host (tools/recomp/nathost.c NATHOST_VRAM), then the sprites src/lspc.c draws from
# that VRAM (tools/boot_blocks.c). Out of git as the ROM; the result must have the md5 the Makefile gives.
#   tools/boot_blocks.sh OUT.h MD5
set -e
out=$1; want=$2
O=build/native/bb; mkdir -p $O
CF="-O1 -w -DM68K_BUS32 -I src -I tools/recomp"
make -s build/recomp/irqpoints.c
[ $O/kof98_native.o -nt build/native/kof98_native.c ] && [ $O/kof98_native.o -nt tools/recomp/native_rt.h ] && [ $O/kof98_native.o -nt tools/recomp/nat_hand.h ] || \
  cc $CF -DRECOMP_IRQCHECK -DNATIVE -DNAT_NHW -DNAT_FRAMEDUMP -c build/native/kof98_native.c -o $O/kof98_native.o
cc -O1 -w -I src -c src/native/nhw.c -o $O/nhw.o
cc -O1 -w -c src/neo/neo_sched.c -o $O/neo_sched.o
cc -O1 -w -c src/neo/upd4990a.c -o $O/upd4990a.o
cc -O1 -w -c src/audio/snd_proto.c -o $O/snd_proto.o
cc $CF -DRECOMP_IRQCHECK -DNAT_FRAMEDUMP -c src/native/nat_nhw.c -o $O/nat_nhw.o
cc $CF -o $O/nathost tools/recomp/nathost.c $O/nat_nhw.o $O/kof98_native.o $O/nhw.o $O/snd_proto.o $O/neo_sched.o \
  $O/upd4990a.o build/recomp/irqpoints.c -lm
cc -O2 -w -I src -o $O/boot_blocks tools/boot_blocks.c src/lspc.c
NATHOST_LAST=0 NATHOST_VRAM=$O/vram0.bin ./$O/nathost build/prog/p68k.bin build/rom/sp-s2.sp1 $O/none /dev/null > $O/nathost.log
./$O/boot_blocks $O/vram0.bin build/rom/000-lo.lo build/kof98/romfs-prod/sprites.blk $out.tmp
m=$(md5sum < $out.tmp | cut -d' ' -f1)
[ "$m" = "$want" ] || { echo "$out: md5 $m, not the tree's $want (Makefile BOOT_BLOCKS_MD5)"; exit 1; }
mv $out.tmp $out
