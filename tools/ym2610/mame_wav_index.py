#!/usr/bin/env python3
"""Which YM2610 stream sample each sample of MAME 0.264's -wavwrite output
is, at -samplerate 55555 (= the stream's rate, no resampler), from MAME's
own arithmetic:
  - sound_manager::update runs every STREAMS_UPDATE_ATTOTIME =
    attotime::from_hz(50) (2e16 as) from time 0; it mixes
    m_samples_this_update = update_period.attoseconds() /
    HZ_TO_ATTOSECONDS(55555) samples (HZ_TO_ATTOSECONDS truncates:
    18000180001800 as) and ends at endtime = m_last_update + that many of
    those periods (sound.cpp);
  - the speaker reads them from a view that starts at
    stream_buffer::time_to_buffer_index(m_last_update, false) =
    attoseconds / m_sample_attos, where m_sample_attos rounds up
    (ATTOSECONDS_PER_SECOND + rate - 1) / rate = 18000180001801 as, the
    index restarting at 0 each second (55555 samples per second).
So wav sample j is stream sample index(j), and the two periods differ by
1 as: a view can start one sample before the previous one ended.

  mame_wav_index.py N_WAV  -> prints the mapping's runs (wav j -> stream j - d)
As a module: wav_index(n) returns the stream index of each of n wav samples."""
import sys
RATE = 55555
ATTO = 10 ** 18
SAF = ATTO // RATE                  # HZ_TO_ATTOSECONDS
SAC = (ATTO + RATE - 1) // RATE     # stream_buffer m_sample_attos
TICK = ATTO // 50                   # attotime::from_hz(50)

def wav_index(n):
    out = []
    last = 0                        # m_last_update, absolute attoseconds
    k = 0
    while len(out) < n:
        k += 1
        now = k * TICK
        period = now - last
        assert period < ATTO
        cnt = period // SAF
        sec, atto = divmod(last, ATTO)
        g = sec * RATE + atto // SAC  # view start, global stream index
        out.extend(range(g, g + cnt))
        last = last + cnt * SAF
    return out[:n]

if __name__ == '__main__':
    n = int(sys.argv[1])
    idx = wav_index(n)
    runs = []
    for j, g in enumerate(idx):
        d = j - g
        if not runs or runs[-1][1] != d: runs.append([j, d])
    print(len(runs), 'runs of (first wav sample, wav - stream):', runs[:20])
