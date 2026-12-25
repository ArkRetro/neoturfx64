#!/usr/bin/env python3
"""tools/turf_pack.py: turfmast's sound pack for the cartridge (docs/TURF_SONIDO.md, paso 4): tools/turf_cut.py's
recordings (build/audio/turf/cut, 55 556 Hz stereo FLAC) as VADPCM WAV64 and rom:/tf/index.bin, the table
src/audio/turf_sound.c plays them by. ROM-derived output (never in git).

Per command (the game's 186 and the coin 0F):
  * channels: mono where the recording's L = R to the sample (each such effect is one ADPCM-A channel, or several, at
    the centre pan of its driver data), else stereo;
  * rate (tools/p3_rate.py's method: libsamplerate's best sinc at an exact ratio): 24 000 Hz for a recording of
    ADPCM-A only (its content is the chip's 18 518 Hz: all of it under 12 kHz), else 32 000 Hz (FM, SSG, ADPCM-B);
  * a loop (tools/turf_loops.py, measured on the recording): the file holds [0, start + period); the period L at
    55 556 Hz goes to L' = the multiple of 16 nearest L x rate / 55556, the file is resampled by L' / L and played
    at 55556 x L' / L Hz (index FREQ); the start goes up to a multiple of 32 (src/audio/p3_sound.c p3_vadpcm_read),
    and tools/p3_loopchk.c --fix writes the loop state;
  * no loop: cut at the last non-zero sample;
  * silent recordings (1089, 108A, 108B: the driver keys them with pan and level 00, B0D = 00): no file, kind
    'silent', so the cartridge knows them and plays nothing.
The rules' data, read here from 200-m1 itself: each effect's header (507B: four stop words, the group D, then
tracks of 5 bytes, pointer, 0 and priority E), the coin's at 24F7, and each command's slot time (the driver's
track time, tools/turf_sound_catalog.py's model of 200-m1: 'length') in output samples.

index.bin (big-endian): "TFSN", u32 count, then count x { u16 word, u8 kind (1 song, 2 effect, 3 silent),
u8 flags (1 loop, 2 stereo), u8 group, u8 tracks, u8 priority[4] (each track's), u32 busy_us,
u32 samples, f32 freq, u16 stops[4] }; then the fade table "FADE" (the driver's 0x1500, 256 bytes: the step of
0A n is that table's byte at n x 16, 4F88).

  python3 -I tools/turf_pack.py [--cut build/audio/turf/cut] [--out build/audio/turf/pack]"""
import argparse, ctypes, json, math, os, struct, subprocess, wave
from pathlib import Path
import numpy as np
ROOT = Path(__file__).resolve().parent.parent
RATE = 55556
# the console's DAC: libdragon's audio_init(32000) sets the AI's divider to round(48 681 818 / 32000) = 1521, so the
# NTSC console plays 32 006.45 Hz (libdragon's audio_get_frequency says 31 995, and the mixer counts with that:
# src/audio/turf_sound.c corrects the step). Every item is resampled to that rate (24 kHz ones to 3/4 of it), so its
# mixer step is exactly 1 (or 3/4) and it plays in real time, as the recording; the loops a hair off it
DAC_HI = 48681818 / 1521; DAC_LO = DAC_HI * 3 / 4
AUDIOCONV = '/workspace/toolchains/package/opt/libdragon/bin/audioconv64'
LOOPCHK = str(ROOT / os.environ.get('P3_LOOPCHK', 'build/audio/p3/p3_loopchk'))
DEC = str(ROOT / os.environ.get('WAV64_DEC', 'build/audio/p3/wav64_dec'))   # (cc -O2 -I$LIBDRAGON/tools/audioconv64/vadpcm -o build/audio/p3/wav64_dec tools/wav64_dec.c)
LIBSRC = str(ROOT / os.environ.get('P3_LIBSRC', 'build/audio/p3/libsamplerate_ac64.so'))


class SRC_DATA(ctypes.Structure):
    _fields_ = [('data_in', ctypes.POINTER(ctypes.c_float)), ('data_out', ctypes.POINTER(ctypes.c_float)),
                ('input_frames', ctypes.c_long), ('output_frames', ctypes.c_long),
                ('input_frames_used', ctypes.c_long), ('output_frames_gen', ctypes.c_long),
                ('end_of_input', ctypes.c_int), ('src_ratio', ctypes.c_double)]


def resample(pcm, ratio):
    """pcm (n, ch) int: libsamplerate src_simple SRC_SINC_BEST_QUALITY at ratio, as tools/p3_rate.py"""
    SRC = ctypes.CDLL(LIBSRC); ch = pcm.shape[1]
    fin = np.ascontiguousarray((pcm.astype(np.float32) / 32768.0).reshape(-1))
    nout = int(len(pcm) * ratio) + 16; fout = np.zeros(nout * ch, np.float32)
    d = SRC_DATA(fin.ctypes.data_as(ctypes.POINTER(ctypes.c_float)), fout.ctypes.data_as(ctypes.POINTER(ctypes.c_float)),
                 len(pcm), nout, 0, 0, 0, ratio)
    assert SRC.src_simple(ctypes.byref(d), 0, ch) == 0
    y = fout[:d.output_frames_gen * ch].astype(np.float64).reshape(-1, ch) * 32768.0
    return np.clip(np.rint(y), -32768, 32767).astype(np.int16)


def load(f):
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-i', str(f), '-f', 's16le', '-'], capture_output=True, check=True).stdout
    return np.frombuffer(raw, '<i2').reshape(-1, 2)


def vadpcm_check(f, src):
    """(SNR dB, saturated samples) of the wav64 f decoded (tools/wav64_dec.c, build/audio/p3/wav64_dec) against src"""
    raw = Path(str(f) + '.raw')
    subprocess.run([DEC, str(f), str(raw)], check=True, stdout=subprocess.DEVNULL)
    d = np.fromfile(raw, '<i2').reshape(-1, src.shape[1]).astype(np.float64); raw.unlink()
    x = src[:len(d)].astype(np.float64); d = d[:len(x)]; e = d - x
    sat = int(np.sum((np.abs(d) >= 32767) & (np.abs(x) < 32000)))
    return round(float(10 * np.log10(np.sum(x * x) / max(np.sum(e * e), 1.0))), 1), sat


def headers(m):
    p3 = lambda o: m[o] | m[o + 1] << 8 | m[o + 2] << 16
    h = {}
    def eff(word, q):
        stops = [m[q + 2 * i] | m[q + 2 * i + 1] << 8 for i in range(4)]
        t = []; x = q + 9
        while p3(x): t.append(m[x + 4]); x += 5
        h[word] = dict(stops=stops, group=m[q + 8], prio=t)
    for bank, tb in ((0x10, 0x8227), (0x11, 0x85a7)):
        for c in range(0x20, 0x100):
            q = p3(tb + (c - 0x20) * 4)
            if q: eff('%02X%02X' % (bank, c), q)
    eff('0F', 0x24f7)
    return h


def main():
    p = argparse.ArgumentParser()
    p.add_argument('--cut', type=Path, default=ROOT / 'build/audio/turf/cut')
    p.add_argument('--out', type=Path, default=ROOT / 'build/audio/turf/pack')
    a = p.parse_args()
    m = (ROOT / 'build/rom/200-m1.m1').read_bytes(); hdr = headers(m)
    cat = {e['cmd']: e for e in json.loads((ROOT / 'build/audio/turf_catalog.json').read_text())}
    idx = json.loads((a.cut / 'cut.json').read_text()); loops = json.loads((a.cut / 'loops.json').read_text())
    w64 = a.out / 'wav64'; tmp = a.out / 'tmp'; w64.mkdir(parents=True, exist_ok=True); tmp.mkdir(exist_ok=True)
    rep = {}
    for k in sorted(idx):
        r = idx[k]; e = cat.get(k) or {}; n = dict(word=k)
        song = k.startswith('00')
        n['kind'] = 'silent' if r['peak'] == 0 else ('song' if song else 'effect')
        if not song:
            n.update(hdr[k]); n['busy_us'] = round(1e6 * (e.get('length') or r['last'] / RATE))
        if n['kind'] == 'silent': rep[k] = n; continue
        adpcma_only = all(c.startswith('PCMA') for c in e.get('chans', ['FM']))
        rate = 24000 if adpcma_only else 32000   # (the nominal rate; the samples are at the DAC's, DAC_HI / DAC_LO)
        fs = DAC_LO if adpcma_only else DAC_HI
        x = load(a.cut / f'{k}.flac'); stereo = not r['lr_equal']
        # a sound panned hard to one side (pan L or R only: the other side under -40 dB of it, ~2 LSB rms; 1071, 1073,
        # 1076, 1077, 1079...): mono of that side, played to that side only (flags 4: left, 8: right)
        if stereo:
            rl, rr = (float(np.sqrt(np.mean(x[:, c].astype(np.float64) ** 2))) for c in (0, 1))
            if min(rl, rr) < 0.01 * max(rl, rr): n['side'] = 'L' if rl > rr else 'R'; x = x[:, :1] if rl > rr else x[:, 1:]; stereo = False
        x = x if stereo or x.shape[1] == 1 else x[:, :1]
        lp = loops.get(k)
        conv = [AUDIOCONV, '-o', str(w64), '--wav-compress', '1'] + ([] if stereo else ['--wav-mono'])
        if lp and not lp.get('ends'):
            s, L = int(lp['start']), int(lp['period'])
            L2 = int(round(L * fs / RATE / 16)) * 16
            body = x[s:s + L]
            ext = np.concatenate([x[:s], body, body[:L // 4 + 4096]])
            y = resample(ext, L2 / L)
            s2 = -(-int(math.ceil(s * L2 / L)) // 32) * 32
            assert s2 + L2 <= len(y), k
            out = y[:s2 + L2]; freq = RATE * L2 / L
            n.update(loop_start=s2, loop_len=L2, loop_len_55k=L, loop_start_55k=s)
            conv += ['--wav-loop', 'true', '--wav-loop-offset', str(s2)]
        else:
            last = r['last'] if not (lp and lp.get('ends')) else int(np.nonzero(np.any(x != 0, axis=1))[0][-1]) + 1
            out = resample(x[:last], fs / RATE); freq = fs
        n.update(rate=rate, freq=freq, stereo=stereo)
        wf = wave.open(str(tmp / f'{k}.wav'), 'wb'); wf.setnchannels(out.shape[1]); wf.setsampwidth(2); wf.setframerate(rate)
        wf.writeframes(out.astype('<i2').tobytes()); wf.close()
        subprocess.run(conv + [str(tmp / f'{k}.wav')], check=True, stdout=subprocess.DEVNULL)
        # the VADPCM encoder can blow up on the SSG's square waves (the decoder saturates, e.g. 0F: SNR -0.6 dB,
        # 118 samples at full scale; the cartridge outputs exactly that, tools/turf_aicheck.py): every item decoded as
        # the console does (tools/wav64_dec.c) and, if it saturates or its SNR is under 20 dB, packed raw (16-bit)
        n['snr_db'], sat = vadpcm_check(w64 / f'{k}.wav64', out)
        if sat or n['snr_db'] < 20:
            subprocess.run(conv[:4] + ['0'] + conv[5:] + [str(tmp / f'{k}.wav')], check=True, stdout=subprocess.DEVNULL)
            n['raw'] = True; n['vadpcm_sat'] = sat
        (tmp / f'{k}.wav').unlink()
        f = w64 / f'{k}.wav64'; b = f.read_bytes()
        n['samples'], loop_len = struct.unpack('>ii', b[12:20])
        if loop_len and loop_len != n['samples'] and not n.get('raw'):   # (the loop state: VADPCM only)
            subprocess.run([LOOPCHK, '--fix', str(f)], check=True, stdout=subprocess.DEVNULL); b = f.read_bytes()
        n['bytes'] = len(b); rep[k] = n
    tmp.rmdir()
    (a.out / 'pack.json').write_text(json.dumps(rep, indent=1))
    ent = b''
    for k, n in sorted(rep.items(), key=lambda kv: int(kv[0], 16)):   # (by word: turf_sound.c's binary search)
        word = int(k, 16)
        kind = {'song': 1, 'effect': 2, 'silent': 3}[n['kind']]
        flags = (1 if 'loop_start' in n else 0) | (2 if n.get('stereo') else 0) | {'L': 4, 'R': 8}.get(n.get('side'), 0)
        prio = (n.get('prio') or [])[:4]; assert len(n.get('prio') or []) <= 4, k
        ent += struct.pack('>HBBBB4BIIf4H', word, kind, flags, n.get('group', 0), len(prio), *(prio + [0] * (4 - len(prio))),
                           n.get('busy_us', 0), n.get('samples', 0), n.get('freq', 0.0), *(n.get('stops') or [0, 0, 0, 0]))
    (w64 / 'index.bin').write_bytes(b'TFSN' + struct.pack('>I', len(rep)) + ent + b'FADE' + m[0x1500:0x1600])
    tot = sum(n.get('bytes', 0) for n in rep.values())
    print('items', len(rep), 'bytes', tot, '(%.1f MB)' % (tot / 2**20))
    for k, n in rep.items():
        if 'loop_start' in n: print(k, 'loop', n['loop_len_55k'], '->', n['loop_len'], 'at %.4f Hz' % n['freq'])


if __name__ == '__main__':
    main()
