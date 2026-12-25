#!/usr/bin/env python3
"""Run kof-audio-test.z64 (make -C src/audio) in ares and check its mixer
output against (a) the host decode of the same WAV64 (tools/wav64_vadpcm.py)
and (b) the MAME 0.264 render (filesystem/audio-src, 48 kHz) brought to the
AI rate. The test ROM plays every stream at the AI rate, so (a) is sample
by sample. Uses Xvfb on --display (started here if it is not running).
  python3 tools/test_audio_ares.py kof-audio-test.z64 --output build/audio-ares"""
import argparse, json, os, re, subprocess, sys, time, wave
from pathlib import Path
import numpy as np
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import wav64_vadpcm as W
from pack_audio import resample

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('rom', type=Path); p.add_argument('--output', type=Path, required=True)
    p.add_argument('--display', default=':93'); p.add_argument('--timeout', type=int, default=600)
    a = p.parse_args()
    out = a.output.resolve(); out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ, DISPLAY=a.display, XDG_DATA_HOME='/workspace/emulator/data146',
               XDG_CONFIG_HOME='/workspace/emulator/config146', XDG_RUNTIME_DIR='/workspace/emulator/runtime',
               LD_LIBRARY_PATH='/workspace/emulator/root/usr/lib/x86_64-linux-gnu',
               VK_DRIVER_FILES='/workspace/emulator/root/usr/share/vulkan/icd.d/lvp_icd.json', LIBGL_ALWAYS_SOFTWARE='1')
    xvfb = None
    if not Path('/tmp/.X11-unix/X' + a.display.lstrip(':')).exists():
        xvfb = subprocess.Popen(['/workspace/emulator/root/usr/bin/Xvfb', a.display, '-screen', '0', '1024x768x24', '-ac', '-nolisten', 'tcp'],
                                env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(2)
    log = out / 'ares.log'
    try:
        with log.open('w') as f:
            ares = subprocess.Popen(['/workspace/emulator/build/rundir/bin/ares', '--setting', 'Video/Driver=OpenGL 3.2',
                                     '--setting', 'Audio/Driver=None',
                                     '--setting', 'General/HomebrewMode=true', '--system', 'Nintendo 64', '--no-file-prompt',
                                     str(a.rom.resolve())], stdout=f, stderr=subprocess.STDOUT, env=env)
            end = time.monotonic() + a.timeout
            while time.monotonic() < end:
                text = log.read_text(errors='replace')
                if 'KOF AUDIO TEST DONE' in text or 'FAIL' in text or 'ASSERTION' in text.upper() or ares.poll() is not None:
                    break
                time.sleep(1)
            ares.terminate()
            try: ares.wait(timeout=10)
            except subprocess.TimeoutExpired: ares.kill(); ares.wait()
    finally:
        if xvfb: xvfb.terminate(); xvfb.wait()
    text = log.read_text(errors='replace')
    assert 'KOF AUDIO TEST DONE' in text, text[-3000:]
    rate = int(re.search(r'KOF AUDIO TEST rate=(\d+)', text)[1])
    result = dict(emulator='ares', ai_rate=rate, policy=re.findall(r'POLICY (\w+) slot=(-?\d+) played=(\d)', text), sounds={})
    # 1. N64 ADPCM-A decode hashes against MAME 0.264's ymfm (build/adpcma_ref
    # of tools/check_adpcma.py) on the user's V-ROM.
    cat = json.loads((ROOT / 'build/audio/catalogue.json').read_text())
    ent = {e['code']: e for e in cat['adpcm_prefixed'] + cat['adpcm_single']}
    def code(k): return k[2:] if k.startswith('00') else k
    hashes = re.findall(r'HASH (\w+) samples=(\d+) fnv=(\w+) us=(\d+)', text)
    import check_adpcma as C
    refs = C.run(ROOT / 'build/adpcma_ref', ROOT / 'build/audio/vrom.bin',
                 ['%x %x %x\n' % (ent[code(k)]['start'] >> 8, ent[code(k)]['end'] >> 8, ent[code(k)]['level_pan']) for k, _, _, _ in hashes])
    result['decode'] = []
    for (k, n, h, us), ref in zip(hashes, refs):
        f = 2166136261
        for v in ref.astype('>i2').tobytes():
            f = ((f ^ v) * 16777619) & 0xffffffff
        result['decode'].append(dict(code=code(k), samples=int(n), ymfm_samples=len(ref), n64_fnv=h, ymfm_fnv='%08X' % f,
                                     identical=int(n) == len(ref) and h == '%08X' % f, n64_decode_us=int(us)))
    result['decode_ok'] = all(d['identical'] for d in result['decode'])
    # 2. CPU per second of output
    result['cpu'] = [dict(voices=int(v), still_playing=int(p), mix_us=int(m), decode_us=int(d))
                     for v, p, m, d in re.findall(r'CPU voices=(\d+) still_playing=(\d+) mix_us=(\d+) decode_us=(\d+)', text)]
    # Expected slots: the 0463 rule on the catalogue (all slots still busy:
    # the test sends the codes without advancing the mixer).
    cat = json.loads((ROOT / 'build/audio/catalogue.json').read_text())
    ent = {e['code']: e for e in cat['adpcm_prefixed'] + cat['adpcm_single']}
    busy = [None, None, None]; expect = []
    for key, _, _ in result['policy']:
        e = ent[key]; g = e['group']; lo, hi = (g - 1, g - 1) if g else (0, 2); c = e['priority']; best = -1
        for i in range(lo, hi + 1):
            if busy[i] is None: best = i; break
            if busy[i] >= c:
                if i < 2: c = busy[i]
                best = i
        if best >= 0: busy[best] = e['priority']
        expect.append(best)
    result['policy_expected'] = expect
    result['policy_ok'] = expect == [int(s) for _, s, _ in result['policy']]
    for m in re.finditer(r'PCM (\w+) key=(\w+) slot=(-?\d+) played=(\d) samples=(\d+)\n(.*?)END \1\n', text, re.S):
        name = m[1]
        vals = np.array([int(h, 16) for line in re.findall(r'D ([0-9A-F]+)', m[6]) for h in re.findall('....', line)], dtype=np.uint16).astype(np.int16)
        pcm = vals.reshape(-1, 2).astype(np.int64)
        wav = ROOT / 'filesystem/audio' / (name + '.wav64')
        if not wav.exists():
            # Native ADPCM-A, played at the AI rate (no resampling): the ymfm
            # reference, pan bits 7/6, mixer volume 0.98.
            e = ent[name[1:]]
            x = C.run(ROOT / 'build/adpcma_ref', ROOT / 'build/audio/vrom.bin', ['%x %x %x\n' % (e['start'] >> 8, e['end'] >> 8, e['level_pan'])])[0].astype(np.float64)
            dec = np.stack([x * 0.98 * bool(e['level_pan'] & 0x80), x * 0.98 * bool(e['level_pan'] & 0x40)], axis=1)
            frate = 8e6 / 432
        else:
            dec, frate = W.decode(wav)
            dec = dec.astype(np.float64)
            if dec.shape[1] == 1: dec = np.repeat(dec, 2, axis=1)
        # The mixer may start a stream a few samples late: align on the
        # first 4096 samples (lag 0..64), then compare.
        def corr(a, b): return float((a * b).sum() / np.sqrt((a ** 2).sum() * (b ** 2).sum() + 1e-9))
        k0 = min(4096, len(dec), len(pcm) - 64)
        lag = max(range(65), key=lambda l: corr(pcm[l:l + k0].astype(np.float64), dec[:k0]))
        pcm = pcm[lag:]
        n = min(len(dec), len(pcm)); got = pcm[:n].astype(np.float64); d = dec[:n]
        diff = np.abs(got - d)
        entry = dict(key=m[2], slot=int(m[3]), played=m[4] == '1', file_rate=frate, samples=n, native=not wav.exists(), lag=lag,
                     max_abs_diff_reference=round(float(diff.max()), 2),
                     within_1_lsb=int((diff <= 1).all(axis=1).sum()),
                     corr_vs_reference=round(float((got * d).sum() / np.sqrt((got ** 2).sum() * (d ** 2).sum() + 1e-9)), 5),
                     silent_after_end=int(np.abs(pcm[len(dec):]).max()) if len(pcm) > len(dec) else 0)
        if wav.exists():   # WAV64 renders: against the MAME render
            with wave.open(str(ROOT / 'filesystem/audio-src' / (name + '.wav'))) as w:
                mame = np.frombuffer(w.readframes(w.getnframes()), dtype='<i2').reshape(-1, 2).astype(np.float64)
            ref = resample(mame, frate, int(round(len(mame) * frate / 48000)))
            k = min(len(ref), len(got))
            e = got[:k] - ref[:k]
            entry['snr_vs_mame_db'] = round(float(10 * np.log10((ref[:k] ** 2).sum() / max((e ** 2).sum(), 1e-9))), 2)
            entry['corr_vs_mame'] = round(float((got[:k] * ref[:k]).sum() / np.sqrt((got[:k] ** 2).sum() * (ref[:k] ** 2).sum() + 1e-9)), 5)
        result['sounds'][name] = entry
    (out / 'validation.json').write_text(json.dumps(result, indent=1) + '\n')
    print(json.dumps(result, indent=1))

if __name__ == '__main__':
    main()
