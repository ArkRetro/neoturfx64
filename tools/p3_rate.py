#!/usr/bin/env python3
"""tools/p3_rate.py --pack build/audio/p3/pack --rate 32000 --out build/audio/p3/pack32: tools/p3_pack.py's pack (its
cut WAVs, --keep-wav) at a lower rate (P3, docs/P3_SONIDO.md 2), by audioconv64's resampler (its libsamplerate, the
same converter).

Without a loop: resampled by RATE / 55556 exactly (the YM2610's rate in MAME, the recordings'), busy times scaled.
With a loop (libdragon's VADPCM loops are whole 16-sample frames): the loop's length L as measured at 55 556 Hz (the
driver's own restarts; when p3_pack.py had moved it to the 16-sample grid by its silent gap, the length before that)
goes to L' = the multiple of 16 nearest L x RATE / 55556, the file is resampled by L' / L exactly and played at
55556 x L' / L Hz (index.bin's FREQ table: a WAV64 header's rate is an integer): the loop lasts what the driver's does, to the sample, and so does
the rest of the file. The loop's start s x L' / L goes on to the next multiple of 32 (libdragon's reader decodes 32 samples, two 9-byte
frames, at a time: from a start on an odd frame its ROM reads lose the DMA's 2-byte phase, src/audio/p3_sound.c
p3_vadpcm_read), and its loop_state and padding are tools/p3_loopchk.c --fix's: the loop is periodic, so
[s', s' + L') sounds as [s, s + L') does (the samples past the end are the loop's first ones again). ROM-derived
output (never in git)."""
import argparse, ctypes, json, os, math, struct, subprocess, wave
from pathlib import Path
import numpy as np
AUDIOCONV = '/workspace/toolchains/package/opt/libdragon/bin/audioconv64'
LOOPCHK = os.environ.get('P3_LOOPCHK', 'build/audio/p3/p3_loopchk')   # cc -O2 -o build/audio/p3/p3_loopchk tools/p3_loopchk.c
LIBSRC = os.environ.get('P3_LIBSRC', 'build/audio/p3/libsamplerate_ac64.so')   # audioconv64's own libsamplerate (its tools/audioconv64/libsamplerate, ENABLE_SINC_BEST_CONVERTER) as a shared library
p = argparse.ArgumentParser()
p.add_argument('--pack', type=Path, required=True); p.add_argument('--rate', type=int, required=True)
p.add_argument('--out', type=Path, required=True)
a = p.parse_args()
src = json.loads((a.pack / 'pack.json').read_text())
(a.out / 'wav64').mkdir(parents=True, exist_ok=True)
tmp = a.out / 'tmp'; tmp.mkdir(exist_ok=True)


def wav_write(path, pcm, rate):
    wf = wave.open(str(path), 'wb'); wf.setnchannels(1); wf.setsampwidth(2); wf.setframerate(rate)
    wf.writeframes(np.asarray(pcm).astype('<i2').tobytes()); wf.close()


class SRC_DATA(ctypes.Structure):
    _fields_ = [('data_in', ctypes.POINTER(ctypes.c_float)), ('data_out', ctypes.POINTER(ctypes.c_float)),
                ('input_frames', ctypes.c_long), ('output_frames', ctypes.c_long),
                ('input_frames_used', ctypes.c_long), ('output_frames_gen', ctypes.c_long),
                ('end_of_input', ctypes.c_int), ('src_ratio', ctypes.c_double)]


SRC = ctypes.CDLL(LIBSRC)


def resample(name, pcm, rin, rout):
    """pcm (at rin) to rout: libsamplerate's src_simple with SRC_SINC_BEST_QUALITY (0) as audioconv64's
    --wav-resample, at the ratio rout / rin (a double: audioconv64 takes only rates up to 48 kHz) and the same
    conversions to float and back (src_short_to_float_array: / 32768; src_float_to_short_array: x 32768, clipped)"""
    fin = (np.asarray(pcm, np.float32) / 32768.0).astype(np.float32)
    nout = int(len(fin) * rout / rin) + 16
    fout = np.zeros(nout, np.float32)
    d = SRC_DATA(fin.ctypes.data_as(ctypes.POINTER(ctypes.c_float)), fout.ctypes.data_as(ctypes.POINTER(ctypes.c_float)),
                 len(fin), nout, 0, 0, 0, rout / rin)
    err = SRC.src_simple(ctypes.byref(d), 0, 1)
    assert err == 0, (name, err)
    y = fout[:d.output_frames_gen].astype(np.float64) * 32768.0
    return np.clip(np.rint(y), -32768, 32767).astype(np.int32)


rep = {}
for name, r in src.items():
    w = wave.open(str(a.pack / 'wav' / (name + '.wav'))); rin = w.getframerate()
    x = np.frombuffer(w.readframes(w.getnframes()), '<i2').astype(np.int32)
    n = dict(r, rate=a.rate)
    conv = [AUDIOCONV, '-o', str(a.out / 'wav64'), '--wav-compress', '1', '--wav-mono']
    if 'loop_offset' in r:
        s, gap = r['loop_offset'], r['gap_samples']
        L = r['loop_length'] - gap            # the measured length (p3_pack.py's silent gap taken back)
        body = x[s:]
        assert gap <= 0 or not body[L:].any(), name   # (what is dropped is the silence p3_pack.py added)
        body = body[:L] if len(body) >= L else np.concatenate([body, np.zeros(L - len(body), np.int32)])
        L2 = int(round(L * a.rate / rin / 16)) * 16
        # head, body and the body's start again past its end (the loop continues there): resampled by L2 / L
        ext = np.concatenate([x[:s], body, body[:L // 4 + 4096]])
        y = resample(name, ext, L, L2)
        s2 = -(-int(math.ceil(s * L2 / L)) // 32) * 32   # (32: src/audio/p3_sound.c p3_vadpcm_read)
        assert s2 + L2 <= len(y), name
        out = y[:s2 + L2]
        freq = rin * L2 / L
        n.update(loop_offset=s2, loop_length=L2, loop_length_55k=L, freq=freq)
        conv += ['--wav-loop', 'true', '--wav-loop-offset', str(s2)]
    else:
        out = resample(name, x, rin, a.rate); freq = float(a.rate)
        n['freq'] = freq
    if 'busy_samples' in r: n['busy_samples'] = math.ceil(r['busy_samples'] * a.rate / rin)
    wav_write(tmp / (name + '.wav'), np.clip(out, -32768, 32767), a.rate)
    subprocess.run(conv + [str(tmp / (name + '.wav'))], check=True, stdout=subprocess.DEVNULL)
    (tmp / (name + '.wav')).unlink()
    f = a.out / 'wav64' / (name + '.wav64'); b = f.read_bytes()
    n['samples'], loop_len = struct.unpack('>ii', b[12:20])
    if loop_len and loop_len != n['samples']:   # a loop not from 0: its loop_state and padding (tools/p3_loopchk.c)
        subprocess.run([LOOPCHK, '--fix', str(f)], check=True, stdout=subprocess.DEVNULL); b = f.read_bytes()
    if 'loop_offset' in n: assert n['samples'] - loop_len == n['loop_offset'] and loop_len == n['loop_length'], name
    n['wav64_bytes'] = len(b); rep[name] = n
tmp.rmdir()
(a.out / 'pack.json').write_text(json.dumps(rep, indent=1))
ents = b''
for c in range(256):
    r = rep.get('%02x' % c)
    ents += struct.pack('>BBBBII', 0, 0, 0, 0, 0, 0) if not r else struct.pack(
        '>BBBBII', {'adpcma': 1, 'adpcmb': 2, 'fm': 3}[r['kind']], r['priority'], 1 if 'loop_offset' in r else 0, 0, r.get('busy_samples', 0), r['samples'])
# then "FREQ" and each command's playback frequency (float, big-endian; 0: none): a WAV64's header holds an integer
# rate, libdragon's waveform_t a float (src/audio/p3_sound.c sets it after wav64_open)
freqs = b''.join(struct.pack('>f', rep['%02x' % c]['freq'] if '%02x' % c in rep else 0.0) for c in range(256))
(a.out / 'wav64' / 'index.bin').write_bytes(b'P3SN' + struct.pack('>I', a.rate) + ents + b'FREQ' + freqs)
print('total wav64 bytes', sum(r['wav64_bytes'] for r in rep.values()))
for k, r in rep.items():
    if 'loop_offset' in r: print(k, 'loop', r['loop_length_55k'], '->', r['loop_length'], 'at %.4f Hz' % r['freq'])
