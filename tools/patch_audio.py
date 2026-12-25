#!/usr/bin/env python3
"""tools/patch_audio.py IN OUT: libdragon's src/audio.c with its buffers' length chosen at build time, for src/audio/p3_sound.c.
libdragon makes every AI buffer 1/25 s long (BUFFERS_PER_SECOND); here 1/P3_AI_BPS s (default 25: libdragon's own). The queue the
sound waits behind is whole buffers, so a shorter buffer is what lets it be short (docs/P3_SONIDO.md 8). Nothing else changes.
Any other audio.c stops the build."""
import sys
s = open(sys.argv[1]).read()
a = '#define BUFFERS_PER_SECOND    25\n'
if s.count(a) != 1: sys.exit('patch_audio.py: %d times, not 1: %r' % (s.count(a), a))
s = s.replace(a, '#ifndef P3_AI_BPS\n#define P3_AI_BPS 25\n#endif\n#define BUFFERS_PER_SECOND    P3_AI_BPS\n')
open(sys.argv[2], 'w').write(s)
