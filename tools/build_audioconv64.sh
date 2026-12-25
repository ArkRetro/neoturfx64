#!/bin/sh
# A copy of the pinned libdragon's audioconv64 whose Opus bitrate can be set
# (KOF_OPUS_BITRATE, bps; unset = audioconv64's automatic 60*50 + rate*channels):
# tools/pack_music.py codes every song at one bitrate chosen by the cartridge
# budget (docs/AUDIO.md §9); and whose Opus rate and frame can be set
# (KOF_OPUS_RATE, Hz, unset = 48000; KOF_OPUS_FRAME, samples, unset = rate/50).
# The N64 decoder builds its CELT custom mode from the file's rate and frame
# (wav64_opus.c): the music is 24 kHz in 512-sample frames, decoded at 24 kHz
# with tools/patch_opus_rsp.py's RSP plans (§9.5). Only those lines of
# conv_wav64.c change.
#   sh tools/build_audioconv64.sh   -> build/audioconv64/tools/audioconv64/audioconv64
set -e
L=${LIBDRAGON_SRC:-/workspace/toolchains/libdragon}
B=${B:-build/audioconv64}
mkdir -p $B/tools
rm -rf $B/tools/audioconv64
cp -r $L/tools/audioconv64 $B/tools/
rm -f $B/tools/audioconv64/*.o $B/tools/audioconv64/*.d $B/tools/audioconv64/audioconv64
ln -sfn $L/tools/common $B/tools/common
# src/ is linked, but for src/audio, copied: its CELT encoder takes KOF_OPUS_SPREAD_NONE (below)
rm -rf $B/src; mkdir -p $B/src
for d in $L/src/*; do ln -sfn $d $B/src/; done
rm $B/src/audio; cp -r $L/src/audio $B/src/audio
ln -sfn $L/include $B/include
python3 - $B/tools/audioconv64/conv_wav64.c <<'EOF'
import sys
p = sys.argv[1]; s = open(p).read()
old = "int bitrate_bps = 60*FRAMES_PER_SECOND + wavOriginalSampleRate * wav.channels;"
assert old in s
s = s.replace(old, old + '\n\t\tif (getenv("KOF_OPUS_BITRATE")) bitrate_bps = atoi(getenv("KOF_OPUS_BITRATE"));')
old = "const int OPUS_SAMPLE_RATE = 48000;"
assert old in s
s = s.replace(old, "int OPUS_SAMPLE_RATE = 48000;")
i = s.find("// When compressing with opus")
assert i > 0
s = s[:i] + 'if (getenv("KOF_OPUS_RATE")) OPUS_SAMPLE_RATE = atoi(getenv("KOF_OPUS_RATE"));\n\t' + s[i:]
old = "int frame_size = wav.sampleRate / FRAMES_PER_SECOND;"
assert old in s
s = s.replace(old, old + '\n\t\tif (getenv("KOF_OPUS_FRAME")) frame_size = atoi(getenv("KOF_OPUS_FRAME"));')
open(p, 'w').write(s)
EOF
# KOF_OPUS_SPREAD_NONE=1: every frame coded without spreading (SPREAD_NONE, what the encoder does at complexity 0),
# so the decoder skips exp_rotation (docs/AUDIO.md 9.9); the rest of the encoder stays at complexity 10
python3 - $B/src/audio/opus/celt_encoder.c <<'EOF'
import sys
p = sys.argv[1]; s = open(p).read()
old = "      ec_enc_icdf(enc, st->spread_decision, spread_icdf, 5);"
assert s.count(old) == 1
s = s.replace(old, '      if (getenv("KOF_OPUS_SPREAD_NONE") && atoi(getenv("KOF_OPUS_SPREAD_NONE"))) st->spread_decision = SPREAD_NONE;\n' + old)
open(p, 'w').write(s)
EOF
cd $B/tools && gcc -std=gnu11 -O2 -w -I../include -o audioconv64/audioconv64 audioconv64/audioconv64.c -lm -pthread
