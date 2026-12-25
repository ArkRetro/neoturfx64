#!/bin/sh
# tools/pul_release.sh TREE: the Pulstar release in TREE (a clean tree of the commit, tools/pul_tree.sh), with the
# explicit command (no diagnosis, replay or profile; KOF_LIVE, KOF_NSCHED), then its checks:
#   - the cartridge's filesystem (build/pulstar/romfs-native, the DFS) holds exactly the files of
#     tools/pul_release_romfs.txt: none missing (the logo, the jingle...) and none of the tests' (replay.bin,
#     calendar.bin);
#   - with PUL_BASE_MAP (a release's link map): `end`, the heap's start, at its position mod 8 KB
#     (docs/BANCO_PULSTAR.md, Regla del heap).
# Prints the md5 of TREE/pulstar-native.z64; exit 1 on a failed build or check.
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$1" || exit 1
make -j2 pulstar-native.z64 GAME=pulstar KOF_DIAG= KOF_REPLAY= KOF_PROF= KOF_LIVE=1 KOF_NSCHED=1 > release.make.log 2>&1 \
  || { echo "RELEASE FAIL: build (release.make.log)"; exit 1; }
sort "$ROOT/tools/pul_release_romfs.txt" > release.romfs.want; ls build/pulstar/romfs-native | sort > release.romfs.have
if ! cmp -s release.romfs.want release.romfs.have; then
  echo "RELEASE FAIL: the cartridge's romfs is not tools/pul_release_romfs.txt (< expected only, > cartridge only):"
  diff release.romfs.want release.romfs.have | grep '^[<>]'; exit 1
fi
echo "romfs: the $(wc -l < release.romfs.have) files expected"
if [ -n "${PUL_BASE_MAP:-}" ]; then
  endof() { awk '$2 == "end" && $3 == "=" {print $1; exit}' "$1"; }
  E1=$(endof "$PUL_BASE_MAP"); E2=$(endof build/pulstar-native.map)
  [ $(( E1 & 0x1fff )) -eq $(( E2 & 0x1fff )) ] || { echo "RELEASE FAIL: end $E2, base $E1 (not equal mod 8 KB)"; exit 1; }
  echo "heap: end $E2, base $E1 (equal mod 8 KB)"
fi
md5sum pulstar-native.z64
