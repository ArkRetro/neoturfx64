#!/bin/sh
# tools/pul_stages.sh DIR PREFIX RESUME N: a game searched stage by stage (docs/PULSTAR_ROM.md "Partida"). Run k
# (DIR/sK, K = 1..N) is tools/pul_search.sh resuming at frame RESUME with the inputs of PREFIX before it
# (PUL_PREFIX/PUL_RESUME), until the stage word 0x101320 changes and PUL_CLEAR_AFTER (default 600) frames more
# (PUL_AFTER_CLEAR=600,0); the next run resumes at the frame where the count changed, with its inputs.txt. A run that finds no way through
# near frame X is made again with the next seed (up to PUL_TRIES, default 8), resuming at X - PUL_BACKOFF (default
# 3000) with that run's inputs before it (they lost no life there: the search undoes every loss) when that is later
# than the stage's start. Each failed run's search.log and inputs.txt are kept as DIR/sK/failT.*. Prints one line
# per run.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
D=$(realpath -m "$1"); P=$(realpath "$2"); R=$3; N=$4
mkdir -p "$D"
k=${PUL_FIRST_STAGE:-1}
while [ $k -le $N ]; do
  s=${PUL_FIRST_SEED:-1}; ok=; P1=$P; R1=$R
  while [ $s -le ${PUL_TRIES:-8} ]; do
    # disk floor: no run starts with less than PUL_MIN_FREE_MB (default 3000) free on the build's filesystem
    F=$(df -Pm "$D" | awk 'NR==2{print $4}')
    [ "$F" -ge ${PUL_MIN_FREE_MB:-3000} ] || { echo "STAGE $k: only ${F} MB free, stopping"; exit 1; }
    PUL_PREFIX=$P1 PUL_RESUME=$R1 PUL_SEED=$s PUL_AFTER_CLEAR=${PUL_CLEAR_AFTER:-600},0 \
      "$ROOT/tools/pul_search.sh" "$D/s$k/run" $((R + ${PUL_STAGE_MAX:-40000})) > /dev/null || true
    L=$D/s$k/run/search.log
    if grep -aq "trigger" "$L" && ! grep -aq "no way through.*stopping" "$L"; then ok=1; break; fi
    mkdir -p "$D/s$k"; cp "$L" "$D/s$k/fail$s.log"; cp "$D/s$k/run/inputs.txt" "$D/s$k/fail$s.inputs.txt" 2>/dev/null || true
    X=$(sed -n 's/^PUL *[0-9]* no way through near frame \([0-9]*\): stopping.*/\1/p' "$L")
    echo "STAGE $k seed $s from $R1: failed near ${X:-?} ($(grep -a '^PUL' "$L" | tail -1))"
    if [ -n "$X" ] && [ $((X - ${PUL_BACKOFF:-3000})) -gt $R1 ]; then
      P1=$D/s$k/fail$s.inputs.txt; R1=$((X - ${PUL_BACKOFF:-3000}))
    fi
    s=$((s + 1))
  done
  [ -n "$ok" ] || { echo "STAGE $k: no seed got through"; exit 1; }
  G=$(sed -n 's/^PUL *[0-9]* END frame=\([0-9]*\).*/\1/p' "$L")
  echo "STAGE $k seed $s from $R1 to $G: $(grep -a 'stage word .*trigger\|END' "$L" | tr '\n' ' ')"
  # the check: the inputs replayed from power-on without save states give the search's END ramsum
  E=$(sed -n 's/^PUL *[0-9]* END .*ramsum=\([0-9a-f]*\).*/\1/p' "$L")
  Q=$(PUL_REPLAY_DIR=$D/s$k/replay "$ROOT/tools/pul_replay.sh" "$D/s$k/run/inputs.txt" "$G" | sed -n 's/.*ramsum=\([0-9a-f]*\).*/\1/p')
  echo "STAGE $k replay at $G: ramsum $Q (search $E)"
  [ -n "$E" ] && [ "$Q" = "$E" ] || { echo "STAGE $k: the replay differs"; exit 1; }
  # the next run starts where the stage count changed (not at the end of this run), so that its search can undo the
  # PUL_CLEAR_AFTER frames after it too
  C=$(sed -n 's/^PUL *\([0-9]*\) stage word .*trigger.*/\1/p' "$L")
  P=$D/s$k/run/inputs.txt; R=$C; k=$((k + 1))
done
