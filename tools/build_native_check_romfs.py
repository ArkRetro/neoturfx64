#!/usr/bin/env python3
"""The capture's files of kof98-native-check.z64 (src/kof_main.c with KOF_NATIVE and KOF_CHECK,
docs/INTEGRATION.md 1.6), all from a MAME 0.264 power-on capture of the user's ROM
(tools/mame/capture_chain_video.lua), never in git:

  irq.bin      per interrupt (the debug.log IN lines): MAME's cycle count since the last
               reset at the handler's entry (u64) and the CRC-32 of e<n>_ram.bin (u32)
  io.bin       the outside world's reads (0x300000-0x35ffff, 0x380000-0x39ffff: ports, the
               sound reply, the calendar bits; tools/recomp/hwchain.c outside()) in the I/O
               log's order up to the last IN line: u32 byte address, u16 data as logged (a
               byte, or a word at an even address), u16 run of equal (address, data) reads
  latch.bin    each sound command (byte write to 0x320000) up to the last IN line: u32 the
               interrupt it follows (-1 before the first), u32 the byte
  inputs.bin   the capture's controls (inputs.txt, the KOF_INPUTS format), as
               tools/recomp/nathost.c reads them: u64 power-on cycle (frame - 1) * 202752,
               u8 field (0/1: P1/P2 stick and buttons, 2: start, 3: coin), u8 bit, u8 value,
               u8 0; then one entry at cycle 2^64 - 1 (never reached)
  expect.bin   per captured picture: u32 frame number (the frame_end that hands it over),
               u32 CRC-32 of MAME's 320x224 picture as RGB888 rows (tools/build_kof98_romfs.py)
  vid.bin      with vidirq.bin (tools/mame/capture_chain_vidirq.lua): per interrupt up to the
               last IN line, the video state when the 68000 took it: u32 CRC-32 of the LSPC
               video RAM (0x8800 big-endian words; the sprite lists MAME's LSPC writes itself,
               0x8600-0x8660 and 0x8680-0x86e0, as 0), u32 CRC-32 of the palette bank the 68000
               sees (0x1000 big-endian words), u8 the system latch (hc259 outputs), 3 bytes 0.
               Each IN line's record is the vector read at most 200 cycles before its cycle
               (the cycle since the last reset, plus the machine cycle of that reset)
  init_sram.bin the backup RAM at power-on (the capture's, MAME's nvram; all zero without one), copied
  dsw.bin      the DIP switches the 68000 read at 0x300001 (one byte, active low; 0xff without a read)
  calendar.bin the power-on date: calendar.txt, else the KOF_EPOCH of the capture's run.sh
               (tools/check_native.sh); u16 year, month, day, day of week (1 = Sunday), hour,
               minute, second

  With PICTURES_BIN (tools/mame/capture_pictures.lua's pictures.bin, a run with the capture's
  inputs and -debug): every picture of its frames goes into expect.bin as well, so the check
  compares the renderer picture by picture there.

  build_native_check_romfs.py CAPTURE_DIR OUT_DIR [PICTURES_BIN]"""
import datetime, re, struct, sys, zlib
from pathlib import Path
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from build_romfs import read_capture, rgb_rows
import capfiles   # (a compressed capture, tools/cap_compact.py, read in place)

cap, out = Path(sys.argv[1]), Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)
FRAME = 202752

def outside(a): return 0x300000 <= a < 0x360000 or 0x380000 <= a < 0x3a0000

# one pass over debug.log: the interrupts, and the reads and latches with the interrupt they follow
irq, ins, reads, latches = bytearray(), [], [], []
in_cyc, resets = [], []   # (each IN line's cycle and the reset it follows, for vid.bin)
n_irq = -1
io_re = re.compile(r'IO([RW]) pc=\w+ a=(\w+) d=(\w+)')
ramf = capfiles.Ram(cap)
with capfiles.open_log(cap) as f:
    for line in f:
        if line.startswith('IO'):
            m = io_re.match(line)
            if not m: continue
            a, d = int(m.group(2), 16), int(m.group(3), 16)
            if m.group(1) == 'R' and outside(a): reads.append((n_irq, a, d))
            elif m.group(1) == 'W' and a == 0x320000:
                assert d <= 0xff, f'word write to 0x320000: {line}'   # (only byte writes seen; a word's high byte would be the command)
                latches.append((n_irq, d))
        elif line.startswith('RESET '):
            resets.append(int(re.search(r'cyc=(\d+)', line).group(1)))
        elif line.startswith('IN n='):
            n = int(re.search(r'n=(\d+)', line).group(1)); cyc = int(re.search(r' cyc=(\d+)', line).group(1))
            assert n == n_irq + 1
            n_irq = n
            in_cyc.append((cyc, len(resets)))
            irq += cyc.to_bytes(8, 'big') + zlib.crc32(ramf.get(n)).to_bytes(4, 'big')
last = n_irq
(out / 'irq.bin').write_bytes(bytes(irq))
# up to the last interrupt's entry: what the run makes before its check there ends it
io = bytearray(); runs = []
for k, a, d in reads:
    if k >= last: break
    if runs and runs[-1][0] == a and runs[-1][1] == d and runs[-1][2] < 0xffff: runs[-1][2] += 1
    else: runs.append([a, d, 1])
for a, d, r in runs: io += struct.pack('>IHH', a, d, r)
(out / 'io.bin').write_bytes(bytes(io))

# the DIP switches the 68000 read (0x300001, or the low byte of a word read of 0x300000): one value in a run (MAME's
# DSW port, set before the run); without a read, MAME's default 0xff
dsw = {d & 0xff for _, a, d in reads if a == 0x300001 or (a == 0x300000 and d > 0xff)}
assert len(dsw) <= 1, f'DIP switches read with more than one value: {sorted(dsw)}'
if (cap / 'init_sram.bin').exists() and any((cap / 'init_sram.bin').read_bytes()):
    (out / 'init_sram.bin').write_bytes((cap / 'init_sram.bin').read_bytes())
else:
    (out / 'init_sram.bin').unlink(missing_ok=True)
(out / 'dsw.bin').write_bytes(bytes([dsw.pop() if dsw else 0xff]))
lat = bytearray()
for k, b in latches:
    if k >= last: break
    lat += struct.pack('>iI', k, b)
(out / 'latch.bin').write_bytes(bytes(lat))

# the video state at each interrupt (tools/mame/capture_chain_vidirq.lua's vidirq.bin)
nvid = 0
if (out / 'vid.bin').exists(): (out / 'vid.bin').unlink()   # (another capture's, in a reused OUT_DIR)
vpath = cap / 'vidirq.bin'
if not vpath.exists() or vpath.stat().st_blocks * 512 < vpath.stat().st_size // 2:
    vpath = cap / 'vidirq.bin.xz' if (cap / 'vidirq.bin.xz').exists() else None
if vpath:
    import lzma
    REC = 13 + 0x11000 + 0x2000
    f = (lzma.open if vpath.suffix == '.xz' else open)(vpath, 'rb')
    # the records in order (streamed: the whole attract's is ~0.5 GB): for each IN line, the last record whose
    # cycle is at most its cycle + 200, which must be the only one within 200 cycles of it
    cur_r, prev_c, nxt = None, None, f.read(REC)
    vid, deltas = bytearray(), {}
    def be(words): return bytes(x for i in range(0, len(words), 2) for x in (words[i + 1], words[i]))
    for n, (c, k) in enumerate(in_cyc[:last + 1]):
        # the cycle since the last reset, on the machine's clock: the reset's cycle (RESET line) where there was one
        g = c + (resets[k - 1] if k else 0)
        while len(nxt) == REC and struct.unpack_from('<Q', nxt, 4)[0] <= g + 200:
            if cur_r is not None: prev_c = struct.unpack_from('<Q', cur_r, 4)[0]
            cur_r, nxt = nxt, f.read(REC)
        assert len(nxt) in (0, REC), 'vidirq: a partial record'
        rc = struct.unpack_from('<Q', cur_r, 4)[0] if cur_r is not None else None
        assert rc is not None and g - 200 <= rc and (prev_c is None or prev_c < g - 200), f'IN n={n}: no single vector read near cycle {g}'
        deltas[g - rc] = deltas.get(g - rc, 0) + 1
        r = cur_r
        vram, pal = bytearray(r[13:13 + 0x11000]), r[13 + 0x11000:]
        # the sprite lists MAME's LSPC writes at the start of every line (neogeo_spr.cpp parse_sprites: 96 entries
        # and an extra 0 at 0x8600 and 0x8680), which nhw does not keep: zero, as kof_main.c ncheck_irq
        for base in (0x8600, 0x8680): vram[2 * base:2 * (base + 97)] = bytes(2 * 97)
        vid += struct.pack('>IIB3x', zlib.crc32(be(vram)), zlib.crc32(be(pal)), r[12])
    f.close()
    (out / 'vid.bin').write_bytes(bytes(vid))
    nvid = len(vid) // 12
    print(f'vid.bin: {nvid} interrupts; IN cycle minus vector read: {dict(sorted(deltas.items()))}')

# the controls (tools/recomp/nathost.c read_inputs)
inp = bytearray()
joy = ['Up', 'Down', 'Left', 'Right', 'A', 'B', 'C', 'D']
if (cap / 'inputs.txt').exists():
    for line in (cap / 'inputs.txt').read_text().split('\n'):
        if not line.strip(): continue
        fr, val = int(line.split()[0]), int(line.split()[-1] == '1')
        fld = None
        if 'Coin 1 ' in line: fld = (3, 0)
        elif 'Coin 2 ' in line: fld = (3, 1)
        elif '1 Player Start' in line: fld = (2, 0)
        elif '2 Players Start' in line: fld = (2, 1)
        else:
            for pl in range(2):
                for b in range(8):
                    if f':JOY{pl + 1} P{pl + 1} {joy[b]} ' in line: fld = (pl, b)
        assert fld, f'input not handled: {line}'
        inp += struct.pack('>QBBBB', (fr - 1) * FRAME, fld[0], fld[1], val, 0)
inp += struct.pack('>QBBBB', (1 << 64) - 1, 0, 0, 0, 0)
(out / 'inputs.bin').write_bytes(bytes(inp))

# the pictures (tools/build_kof98_romfs.py)
fmap = {}
for line in (cap / 'frames.txt').read_text().split('\n'):
    if not line: continue
    n, sec, atto = (int(x) for x in line.split())
    c12 = (sec * 10**18 + atto) * 12; fr = FRAME * 10**12
    k = (c12 + fr // 2) // fr
    if abs(c12 - k * fr) < 10**12: fmap[k] = n
fmap[0] = 0
by_file = {n: k for k, n in fmap.items()}
exp = bytearray()
for f in sorted(cap.glob('frame_*.bin')):
    n = int(f.stem[6:]); k = by_file.get(n)
    if k is None or fmap.get(k - 1) != n - 1: print(f'{f.name}: no frame_end matches it, skipped'); continue
    base, final, writes, px = read_capture(f)
    exp += struct.pack('>II', k - 1, zlib.crc32(rgb_rows(px)))
npic = 0
if len(sys.argv) > 3 and sys.argv[3]:
    have = {struct.unpack_from('>I', exp, i)[0]: struct.unpack_from('>I', exp, i + 4)[0] for i in range(0, len(exp), 8)}
    REC = 8 + 320 * 224 * 4
    with open(sys.argv[3], 'rb') as f:
        while True:
            h = f.read(8)
            if not h: break
            n, w, hh = struct.unpack('<IHH', h); px = f.read(w * hh * 4)
            assert (w, hh) == (320, 224) and len(px) == w * hh * 4, 'pictures.bin: a partial record'
            k = by_file.get(n)
            assert k is not None and fmap.get(k - 1) == n - 1, f'pictures.bin: frame {n} has no frame_end'
            c = zlib.crc32(rgb_rows(px))
            if k - 1 in have: assert have[k - 1] == c, f'pictures.bin: frame {n} differs from frame_{n:06d}.bin'
            else: have[k - 1] = c; npic += 1
    exp = bytearray(b''.join(struct.pack('>II', k, c) for k, c in sorted(have.items())))
(out / 'expect.bin').write_bytes(bytes(exp))

# the power-on date
if (cap / 'calendar.txt').exists():
    y, mo, d, dw, h, mi, se = (int(x) for x in (cap / 'calendar.txt').read_text().split())
else:
    e = re.search(r'KOF_EPOCH=(\d+)', (cap / 'run.sh').read_text())
    assert e, f'{cap}: power-on date unknown'
    t = datetime.datetime.fromtimestamp(int(e.group(1)), datetime.timezone.utc)
    y, mo, d, dw, h, mi, se = t.year, t.month, t.day, (t.weekday() + 1) % 7 + 1, t.hour, t.minute, t.second
(out / 'calendar.bin').write_bytes(struct.pack('>HBBBBBB', y, mo, d, dw, h, mi, se))
print(f'{out}: {len(irq) // 12} interrupts, {sum(r for _, _, r in runs)} outside reads in {len(runs)} runs, {len(lat) // 8} latches, '
      f'{len(inp) // 12 - 1} input changes, {len(exp) // 8} pictures ({npic} from pictures.bin), {nvid} video states, calendar {y}-{mo:02d}-{d:02d} dow {dw} {h:02d}:{mi:02d}:{se:02d}')
