#!/usr/bin/env python3
"""tools/p3_pack.py: tools/p3_render.py's MAME recordings cut into one WAV64 per sound command, plus the cartridge's
index of the commands (P3, docs/P3_SONIDO.md). ROM-derived output (never in git).

Every cut starts at the emulated time of the command's latch write (render.jsonl), so the driver's latency from the
command to the sound stays in the file. Times on the YM2610 come from the recording's ym.log (every Z80 write):
  * ADPCM-A (C0-FF): the key-on of the slot's channel (port B reg 00, bit 7 clear) and the flag reset of that
    channel (port A reg 1C), where the driver frees the slot (0376's byte 0 back to 0): the slot's busy time, which the
    cartridge's priority rule uses. The cut ends at the last non-zero sample.
  * ADPCM-B (80-BF): its key-ons (port A reg 10 = 0x80). A record with the loop flag is restarted by the driver at
    every end of the sample from the loop start (04C3/the EOS poll): the file holds the first play and one restart,
    and loops from the first restart's key-on. The restart is a fresh start of the chip's decoder, so every later
    pass is the same samples. VADPCM decodes in 16-sample frames: the loop start is put on a frame by the samples of
    silence before the command's first key-on (at most 15 kept or added, 0.27 ms), and the loop's length by the
    silent gap before the second restart (the driver's own end-of-sample poll, one IRQ, decides that gap).
  * Mono: the driver pans every record to both sides (ADPCM-A level/pan C0-DF, ADPCM-B 0xC0); L = R is checked.

  python3 -I tools/p3_pack.py --render build/audio/p3/render --catalogue build/audio/pulstar_catalogue.json \
      --out build/audio/p3/pack [--keep-wav]"""
import argparse, json, os, re, struct, subprocess, wave
from pathlib import Path
import numpy as np

AUDIOCONV = '/workspace/toolchains/package/opt/libdragon/bin/audioconv64'
LOOPCHK = os.environ.get('P3_LOOPCHK', 'build/audio/p3/p3_loopchk')   # cc -O2 -o build/audio/p3/p3_loopchk tools/p3_loopchk.c


def t_of(s):
    a, b = s.split('.'); return int(a) + float('0.' + b.replace(',', ''))


def ym_events(path):
    """(time, port, reg, data) of every YM2610 data write."""
    out, addr = [], {4: 0, 6: 0}
    for l in open(path):
        s, at, port, d, pc = map(int, l.split())
        if port in (4, 6): addr[port] = d
        elif port in (5, 7): out.append((s + at / 1e18, port - 1, addr[port - 1], d))
    return out


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--render', type=Path, required=True)
    p.add_argument('--catalogue', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--keep-wav', action='store_true')
    a = p.parse_args()
    cat = {int(e['command'], 16): e for e in json.loads(a.catalogue.read_text())}
    (a.out / 'wav').mkdir(parents=True, exist_ok=True); (a.out / 'wav64').mkdir(parents=True, exist_ok=True)
    report = {}
    for work in sorted(d for d in a.render.iterdir() if (d / 'render.jsonl').exists()):
        ev = [json.loads(l) for l in open(work / 'render.jsonl')]
        ym = ym_events(work / 'ym.log')
        w = wave.open(str(work / 'render.wav')); rate = w.getframerate(); assert w.getnchannels() == 2
        pcm = np.frombuffer(w.readframes(w.getnframes()), '<i2').reshape(-1, 2)
        for i, e in enumerate(ev):
            if e['kind'] != 'start': continue
            cmd = int(e['label'], 16); rec = cat[cmd]
            t0 = next(t_of(x['time']) for x in ev[i:] if x['kind'] == 'write' and x['value'] == cmd)
            t1 = next(t_of(x['time']) for x in ev[i:] if x['kind'] == 'end')
            win = [y for y in ym if t0 <= y[0] < t1]
            s0, s1 = int(t0 * rate), int(t1 * rate)
            seg = pcm[s0:s1]
            lr_equal = bool(np.array_equal(seg[:, 0], seg[:, 1]))
            mono = seg[:, 0].astype(np.int32) if lr_equal else ((seg[:, 0].astype(np.int32) + seg[:, 1]) >> 1)
            info = {'rate': rate, 'lr_equal': lr_equal, 'kind': rec['kind'], 'priority': rec['priority']}
            loop = None
            if rec['kind'] == 'fm':   # 7F, 08AF: no slot of the ADPCM's, no loop; the cut ends at its last sound
                nz = np.nonzero(mono)[0]
                assert len(nz) and nz[-1] < len(mono) - rate // 2, 'FM %02X: not silent at the window end' % cmd
                info['keyon_s'] = nz[0] / rate
            elif rec['kind'] == 'adpcma':
                ons = [y for y in win if y[1] == 6 and y[2] == 0 and not y[3] & 0x80 and y[3] & 0x38]
                assert ons, 'no key-on for %02X' % cmd
                ch = ons[0][3] & 0x38
                rel = [y for y in win if y[1] == 4 and y[2] == 0x1C and y[3] & ch and y[0] > ons[0][0]]
                info.update(keyon_s=ons[0][0] - t0, channel_bit=ch)
                if rec['repeat'] == 0xFF:   # the driver restarts it at every end: as the ADPCM-B loops below
                    ks = [y[0] for y in ons if y[3] & ch]
                    loop = (ks[1], ks[2]) if len(ks) >= 3 else None
                    assert loop, 'looping ADPCM-A %02X: fewer than three key-ons in the window' % cmd
                else:
                    assert rel, 'no slot release for %02X' % cmd
                    info['busy_samples'] = int(round((rel[0][0] - t0) * rate))
            else:
                ons = [y[0] for y in win if y[1] == 4 and y[2] == 0x10 and y[3] == 0x80]
                assert ons, 'no ADPCM-B key-on for %02X' % cmd
                info['keyon_s'] = ons[0] - t0
                if rec['loop']:
                    assert len(ons) >= 3, 'looping %02X: fewer than three key-ons in the window' % cmd
                    # loop start = start: the first play is already a pass from the decoder's start (a restart gives
                    # the same samples, up to MAME's resampling phase), so the file is one pass and loops from it
                    loop = (ons[0], ons[1]) if rec['loop_start'] == rec['start'] else (ons[1], ons[2])
            if loop:
                k1, k2 = (int(round((k - t0) * rate)) for k in loop)
                lead = (-k1) % 16   # silence added before the command's first sound: the loop start on a frame
                if lead > 7: lead -= 16   # ... or taken away (at most 8 either way)
                keyon = int(info['keyon_s'] * rate)
                assert keyon + min(lead, 0) >= 0 and not mono[:max(0, -lead)].any(), 'no silence to trim before %02X' % cmd
                body = mono[k1:k2]
                length = len(body)
                gap = (-length) % 16
                if gap > 7: gap -= 16
                tail = body[length + gap:] if gap < 0 else None
                assert gap >= 0 or not tail.any(), 'loop gap of %02X is not silent' % cmd
                body = np.concatenate([body, np.zeros(gap, np.int32)]) if gap >= 0 else body[:length + gap]
                head = mono[:k1]
                head = np.concatenate([np.zeros(lead, np.int32), head]) if lead >= 0 else head[-lead:]
                out = np.concatenate([head, body])
                info.update(loop_offset=len(head), loop_length=len(body), lead_samples=lead, gap_samples=gap,
                            loop_period_s=(loop[1] - loop[0]))
                assert len(head) % 16 == 0 and len(body) % 16 == 0
            else:
                nz = np.nonzero(mono)[0]
                out = mono[:nz[-1] + 1] if len(nz) else mono[:1]
            info['samples'] = len(out); info['seconds'] = len(out) / rate
            name = '%02x' % cmd
            wf = wave.open(str(a.out / 'wav' / (name + '.wav')), 'wb'); wf.setnchannels(1); wf.setsampwidth(2)
            wf.setframerate(rate); wf.writeframes(np.clip(out, -32768, 32767).astype('<i2').tobytes()); wf.close()
            conv = [AUDIOCONV, '-o', str(a.out / 'wav64'), '--wav-compress', '1', '--wav-mono']
            if loop: conv += ['--wav-loop', 'true', '--wav-loop-offset', str(info['loop_offset'])]
            subprocess.run(conv + [str(a.out / 'wav' / (name + '.wav'))], check=True, stdout=subprocess.DEVNULL)
            if loop and info['loop_offset']:   # a loop not from 0: its loop_state and padding (tools/p3_loopchk.c)
                subprocess.run([LOOPCHK, '--fix', str(a.out / 'wav64' / (name + '.wav64'))], check=True, stdout=subprocess.DEVNULL)
            info['wav64_bytes'] = (a.out / 'wav64' / (name + '.wav64')).stat().st_size
            if not a.keep_wav: (a.out / 'wav' / (name + '.wav')).unlink()
            report[name] = info
            print(name, json.dumps(info), flush=True)
    (a.out / 'pack.json').write_text(json.dumps(report, indent=1))
    # rom:/p3/index.bin, big-endian: "P3SN", 256 entries of (kind, priority, flags, 0, busy samples, samples):
    # kind 0 none, 1 ADPCM-A (slot rule 0376), 2 ADPCM-B (slot FCD0, 04C3), 3 FM/SSG (7F, 08AF); flags bit 0 loops
    ents = b''
    for c in range(256):
        r = report.get('%02x' % c)
        if not r: ents += struct.pack('>BBBBII', 0, 0, 0, 0, 0, 0); continue
        ents += struct.pack('>BBBBII', {'adpcma': 1, 'adpcmb': 2, 'fm': 3}[r['kind']], r['priority'], 1 if 'loop_offset' in r else 0,
                            0, r.get('busy_samples', 0), r['samples'])
    (a.out / 'wav64' / 'index.bin').write_bytes(b'P3SN' + struct.pack('>I', report and next(iter(report.values()))['rate']) + ents)
    print('total wav64 bytes', sum(r['wav64_bytes'] for r in report.values()))


if __name__ == '__main__':
    main()
