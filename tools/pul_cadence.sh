#!/bin/sh
# tools/pul_cadence.sh [CAPTURE...]: the original's logic cadence per VBlank (tools/pul_cadence.py: the main loop's
# counter 0x101008 at each IRQ1 of the MAME 0.264 capture) against the port's, EQUAL or DIFF per capture and side.
#   build/cad/CAP.mame (and CAP.mame.sum, the frames without a logic step) are made once from build/cap/CAP.
#   NFD_DIR=DIR: the nathost dumps DIR/CAP.nfd (tools/check_native.sh NATIVE_KEEP=1 writes build/native/host/CAP.nfd):
#     their table build/cad/CAP.nfd, compared IRQ by IRQ with MAME's.
#   NFD_TABLES=1: build/cad/CAP.nfd as tools/check_native.sh NATIVE_CAD=1 NATIVE_FD_C=1 wrote it (framediff.c, the
#     run's RAM at each IRQ), compared IRQ by IRQ with MAME's.
#   ARES_DIR=DIR: the ares logs DIR/CAP.log of the check cartridge (KOF_LIVE=1 KOF_NSCHED=1, tools/test_pulstar_ares.py):
#     the cartridge compares the CRC32 of the whole work RAM, 0x101008 included, with MAME's at every IRQ.
# Default captures: every build/cap/*/ with e_chunks. Exit 1 when any side differs.
set -e
cd "$(dirname "$0")/.."
mkdir -p build/cad
caps=${*:-$(ls -d build/cap/*/e_chunks 2>/dev/null | sed 's|build/cap/||;s|/e_chunks||')}
st=0
for c in $caps; do
  [ -s build/cad/$c.mame ] || python3 tools/pul_cadence.py mame build/cap/$c build/cad/$c.mame 2> build/cad/$c.mame.sum
  printf '%s: MAME %s\n' $c "$(head -1 build/cad/$c.mame.sum)"
  if [ -n "$NFD_DIR" ] && [ -e "$NFD_DIR/$c.nfd" ]; then
    python3 tools/pul_cadence.py nfd build/cap/$c "$NFD_DIR/$c.nfd" build/cad/$c.nfd 2> build/cad/$c.nfd.sum
    printf '%s: nathost ' $c; python3 tools/pul_cadence.py compare build/cad/$c.mame build/cad/$c.nfd || st=1
  fi
  if [ -n "$NFD_TABLES" ] && [ -s build/cad/$c.nfd ]; then   # (tools/check_native.sh NATIVE_CAD=1 NATIVE_FD_C=1)
    printf '%s: nathost ' $c; python3 tools/pul_cadence.py compare build/cad/$c.mame build/cad/$c.nfd || st=1
  fi
  if [ -n "$ARES_DIR" ] && [ -e "$ARES_DIR/$c.log" ]; then
    printf '%s: ares ' $c; python3 tools/pul_cadence.py ares build/cap/$c "$ARES_DIR/$c.log" || st=1
  fi
done
exit $st
