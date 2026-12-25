#!/usr/bin/env python3
"""tools/ares_live_ok.py [LOG]: exit 0 only if a kof98-native-check.z64 run in ares (build/ares-kof98/ares.log by
default; tools/test_kof98_ares.py) ended its checks with no difference from the MAME 0.264 capture: KOF LIVE done,
and its last KOF LIVE checks line with irqs > 0, cycles_bad=0, ram_bad=0 and every picture equal.
tools/test_kof98_ares.py alone exits 0 when the run ends, whatever the checks found (make test-native-ares)."""
import re, sys

text = open(sys.argv[1] if len(sys.argv) > 1 else 'build/ares-kof98/ares.log', errors='replace').read()
lines = re.findall(r'KOF LIVE checks .*', text)
if 'KOF LIVE done' not in text or not lines:
    sys.exit('ares_live_ok: the run did not end its checks')
f = dict(re.findall(r'(\w+)=(\d+)', lines[-1]))
bad = [k for k in ('cycles_bad', 'ram_bad') if int(f.get(k, 1))]
if int(f.get('irqs', 0)) == 0: bad.append('irqs=0')
if f.get('pictures') != f.get('equal'): bad.append('pictures')
print(lines[-1])
if bad: sys.exit('ares_live_ok: differences from the capture: ' + ', '.join(bad))
