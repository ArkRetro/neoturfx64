#!/usr/bin/env python3
"""libdragon's libopus (src/audio/libopus.c, the unity build of the CELT codec) for kof98's music decoder, written to
OUT_DIR: libopus.c, libopus_internal.h and a copy of opus/ with this script's changes (OUT_DIR holds every source,
so a changed header is the one every file sees). Every change keeps the decoder's output bit for bit
(src/audio/test/opus_bench.c compares the PCM hash of whole songs with libdragon's build).
  patch_libopus.py LIBDRAGON_SRC/src/audio OUT_DIR"""
import os, sys
src, out = sys.argv[1], sys.argv[2]
os.makedirs(os.path.join(out, 'opus'), exist_ok=True)

PATCHES = {   # 'opus/<file>': [(old, new), ...]
    # EC_CLZ: the VR4300 has no clz instruction and gcc calls libgcc's __clzdi2 (a loop over 64 bits). The same
    # count, for the nonzero 32-bit values EC_ILOG is defined for: two compares and a table of 256 bytes.
    'opus/ecintrin.h': [(
        '#elif __GNUC_PREREQ(3,4)\n',
        '#elif defined(N64)\n'
        'extern const unsigned char kof_clz8[256];\n'
        'static __inline int kof_clz32(opus_uint32 _x){\n'
        '  int n=0;\n'
        '  if(_x<0x10000U){n=16;_x<<=16;}\n'
        '  if(_x<0x1000000U){n+=8;_x<<=8;}\n'
        '  return n+kof_clz8[_x>>24];\n'
        '}\n'
        '# define EC_CLZ0    (32)\n'
        '# define EC_CLZ(_x) (kof_clz32(_x))\n'
        '#elif __GNUC_PREREQ(3,4)\n')],
    # kof_opus_before_rsp(): called right before the decoder queues its RSP work for the frame (src/audio/kof_audio.c
    # decodes inside the mixer's RSP wait and waits there for the mixer alone). A no-op unless the program defines it.
    'opus/celt_decoder.c': [(
        '   }\n\n   #ifdef N64\n   rspq_highpri_begin();\n   #endif\n',
        '   }\n\n   #ifdef N64\n   kof_opus_before_rsp();\n   rspq_highpri_begin();\n   #endif\n'), (
        # freq (denormalise_bands' output, the RSP IMDCT's input, which the CPU never reads back) in uncached memory:
        # cached, each line cost a fill when written and a write-back before the RSP's DMA
        '      freq[0] = realloc(freq[0], N * 2 * sizeof(celt_sig));\n',
        '      if (freq[0]) free_uncached(freq[0]);\n'
        '      freq[0] = malloc_uncached(N * 2 * sizeof(celt_sig));\n'), (
        # ... allocated once, at boot (kof_celt_freq_reserve, called by src/audio/kof_audio.c for the music's frame):
        # file-scope instead of celt_synthesis' statics, so that the sound allocates nothing while it plays
        '   static celt_sig *freq[2] = {0}; static int freq_N = 0;\n',
        '   celt_sig **freq = kof_celt_freq;\n'
        '#define freq_N kof_celt_freq_N\n'), (
        '#ifndef RESYNTH\nstatic\n#endif\nvoid celt_synthesis(',
        '#ifdef N64\n'
        '/* KOF98 (tools/patch_libopus.py): celt_synthesis\' freq buffers, uncached; N samples per channel */\n'
        'static celt_sig *kof_celt_freq[2]; static int kof_celt_freq_N;\n'
        'void kof_celt_freq_reserve(int N) {\n'
        '   if (kof_celt_freq_N >= N) return;\n'
        '   if (kof_celt_freq[0]) free_uncached(kof_celt_freq[0]);\n'
        '   kof_celt_freq[0] = malloc_uncached(N * 2 * sizeof(celt_sig));\n'
        '   kof_celt_freq[1] = kof_celt_freq[0] + N;\n'
        '   kof_celt_freq_N = N;\n'
        '}\n'
        '#endif\n'
        '#ifndef RESYNTH\nstatic\n#endif\nvoid celt_synthesis('), (
        '#include <rspq.h>\n#else\n',
        '#include <rspq.h>\n'
        '/* KOF98 (tools/patch_libopus.py) */\n'
        '__attribute__((weak)) void kof_opus_before_rsp(void) {}\n'
        '#else\n')],
    # celt_udiv/celt_sudiv: divu costs 37 cycles. libopus' own exact division by a divisor up to 256 (its ARM
    # builds use it): a 32x32 multiply by a reciprocal from SMALL_DIV_TABLE and one correction step.
    'opus/entcode.h': [(
        '#ifdef OPUS_ARM_ASM\n#define USE_SMALL_DIV_TABLE\n#endif\n',
        '#if defined(OPUS_ARM_ASM) || defined(N64)\n#define USE_SMALL_DIV_TABLE\n#endif\n')],
    'opus/entcode.c': [(
        '#if !defined(EC_CLZ)\n',
        '#if defined(N64)\n'
        '/*KOF98: leading zeros of a byte (8 for 0, never read: kof_clz32 looks up a nonzero top byte).*/\n'
        'const unsigned char kof_clz8[256]={\n'
        + ''.join('  ' + ','.join(str(8 - b.bit_length()) for b in range(r, r + 16)) + ',\n' for r in range(0, 256, 16)) +
        '};\n'
        '#endif\n'
        '#if !defined(EC_CLZ)\n')],
}

def write(rel, text):
    p = os.path.join(out, rel)
    if os.path.exists(p) and open(p).read() == text: return
    open(p, 'w').write(text)

# KOF_OPUS_SKIP=file,file...: leave those files as libdragon has them (measurements of one change at a time)
for rel in filter(None, os.environ.get('KOF_OPUS_SKIP', '').split(',')): PATCHES.pop(rel)
for name in sorted(os.listdir(os.path.join(src, 'opus'))):
    rel = 'opus/' + name
    s = open(os.path.join(src, rel)).read()
    for old, new in PATCHES.get(rel, []):
        assert s.count(old) == 1, (rel, old[:60])
        s = s.replace(old, new)
    write(rel, s)
for rel in ('libopus.c', 'libopus_internal.h'):
    write(rel, open(os.path.join(src, rel)).read())
