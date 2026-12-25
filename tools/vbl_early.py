#!/usr/bin/env python3
"""Frames whose IRQ1 MAME's 68000 saw one cycle early, read off a power-on
chain capture: the checker of src/neo/neo_sched.c (the scheduler model that
works them out; docs/CPU.md section 5). hwchain is run with HWCHAIN_EARLY
(the given frames in place of the model); where an interrupt is taken later
than MAME's with the same registers, that frame's raise is marked early and
the run repeated. Writes CAPTURE/vbl_early.txt (one frame per line); hwchain
with the model then checks that the raises where the model's early IRQ1
moved the interrupt are these frames.

  vbl_early.py HWCHAIN IMAGE BIOS CAPTURE [INPUTS]"""
import os, re, subprocess, sys
from pathlib import Path
hw, image, bios, cap = sys.argv[1:5]
inputs = sys.argv[5] if len(sys.argv) > 5 else '/dev/null'
out = Path(cap) / 'vbl_early.txt'
frames = []
out.write_text('')
for _ in range(64):
    env = dict(os.environ, HWCHAIN_INPUTS=inputs, HWCHAIN_EARLY=','.join(map(str, frames)), HWCHAIN_EARLY_PRINT='1')
    r = subprocess.run([hw, image, bios, cap], env=env, capture_output=True, text=True)
    if r.returncode == 0: break
    err = r.stderr.splitlines()
    k = next((i for i, l in enumerate(err) if l.startswith('MISMATCH')), None)
    m = re.match(r'MISMATCH irq (\d+) cycles got=(\d+) want=(\d+)', err[k]) if k is not None else None
    raised = [int(re.match(r'VBL frame (\d+)', l).group(1)) for l in err[:k] if l.startswith('VBL frame')] if k else []
    if not m or int(m.group(2)) <= int(m.group(3)) or not raised or raised[-1] in frames:
        out.unlink()
        sys.exit(f'{cap}: fails, and not by an early interrupt:\n' + '\n'.join(l for l in err if not l.startswith('VBL'))[-600:])
    frames.append(raised[-1])
    print(f'{cap}: interrupt {m.group(1)} taken {int(m.group(2)) - int(m.group(3))} cycles late: frame {raised[-1]} early')
else:
    out.unlink()
    sys.exit(f'{cap}: too many early frames')
out.write_text(''.join(f'{f}\n' for f in frames))
print(f'{out}: {len(frames)} early frames')
