#!/bin/sh
# tools/cov_publish.sh DIR NAME: a traced coverage run (tools/cov_run.sh, cov_host.sh, cov_windows.py, cov_trace.sh in
# DIR) as lane A's trace build/cap/tr_cov_NAME (docs/COVERAGE.md): pcs.jsonl (tools/cov_pcs.py, the cover format that
# native_funcs.py / native68k.py / recomp68k.py read with --trace), the inputs and frames it replays, drive.log for
# the phases, and run.sh that traces it again in MAME (inputs.txt and frames.txt are all it needs).
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
D=$(realpath "$1"); T=$ROOT/build/cap/tr_cov_$2
mkdir -p $T
cp $D/pcs.jsonl $D/inputs.txt $D/frames.txt $T/
[ -f $D/drive.log ] && grep -a "KOF COV" $D/drive.log > $T/drive.log
[ -f $D/bios ] && cp $D/bios $T/   # the BIOS of the run (tools/cov_run.sh KOF_BIOS)
[ -f $D/dsw ] && cp $D/dsw $T/     # its DIP switches (tools/cov_run.sh KOF_DSW)
cat > $T/run.sh <<EOF
#!/bin/sh
# coverage trace (docs/COVERAGE.md): the frames of frames.txt of the run recorded in inputs.txt, traced in MAME 0.264
cd "\$(dirname "\$0")"
exec ../../../tools/cov_trace.sh "\$PWD"
EOF
chmod +x $T/run.sh
du -sh $T
