#!/bin/sh
# tools/pul_maxload.sh INPUTS END OUT: the maximum-load test of Pulstar from power-on. Replays INPUTS (a game's
# KOF_INPUTS, e.g. build/cov/game/s6_145998.inputs.txt) in MAME 0.264 in the search's conditions (euro BIOS, DSW 0xbf,
# fresh nvram, fixed date; PUL_SAVERAM as tools/pul_search.sh) with tools/mame/pul_objcount.lua up to END, and writes in
# OUT: obj.txt (objects in use per frame, player and enemy pools), windows.txt (the 10 heaviest 300-frame windows of
# play, from 3900 on, and the heaviest of each stage word: the frames to measure) and pads_inputs.txt (the pad script:
# INPUTS itself, frame numbers from power-on; tools/replay_pads.py converts it for an N64 build, DSW 0xbf).
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd); IN=$(realpath "$1"); OUT=$(realpath -m "$3"); mkdir -p "$OUT/cfg"; cd "$OUT"
rm -rf nvram; [ -n "$PUL_SAVERAM" ] && { mkdir -p nvram/pulstar; cp "$(realpath "$PUL_SAVERAM")" nvram/pulstar/saveram; }
printf '<?xml version="1.0"?>\n<mameconfig version="10">\n    <system name="pulstar">\n        <input>\n            <port tag=":DSW" type="DIPSWITCH" mask="64" defvalue="64" value="0" />\n        </input>\n    </system>\n</mameconfig>\n' > cfg/pulstar.cfg
LD_PRELOAD=$ROOT/build/fixtime.so KOF_EPOCH=${KOF_EPOCH:-1796539434} KOF_INPUTS=$IN PUL_END=$2 /usr/games/mame pulstar \
  -rompath "${KOF_ROM_DIR:-/home/user/roms}" -bios euro -video none -sound none -noreadconfig -skip_gameinfo -nothrottle \
  -autoboot_delay 0 -autoboot_script "$ROOT/tools/mame/pul_objcount.lua" -cfg_directory cfg -nvram_directory nvram 2>&1 | grep -a '^OBJ' > obj.txt
cp "$IN" pads_inputs.txt
python3 - <<'PY' > windows.txt
f, t, w = [], [], []
for l in open('obj.txt'):
    _, a, p, e, wd = l.split()
    if int(a) >= 3900: f.append(int(a)); t.append(int(p) + int(e)); w.append(int(wd))
W = 300; win = []; s = sum(t[:W]); best = {}
for i in range(len(t) - W):
    win.append((s, i))
    if w[i + W - 1] == w[i] and (w[i] not in best or s > best[w[i]][0]): best[w[i]] = (s, i)
    s += t[i + W] - t[i]
win.sort(reverse=True); pick = []
for s, i in win:
    if all(abs(i - j) >= W for _, j in pick): pick.append((s, i))
    if len(pick) == 10: break
out = lambda s, i: print('%d %d mean %.1f max %d word %d' % (f[i], f[i + W - 1], s / W, max(t[i:i + W]), w[i]))
print('# the 10 heaviest 300-frame windows (objects in use, both pools)')
for s, i in sorted(pick, key=lambda x: x[1]): out(s, i)
print('# the heaviest of each stage word')
for k in sorted(best): out(*best[k])
PY
