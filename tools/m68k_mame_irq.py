#!/usr/bin/env python3
"""Interrupt sampling points of MAME 0.264's 68000 (docs/CPU.md, "Temporizacion").

MAME's cycle-exact 68000 (src/devices/cpu/m68000/m68000-sdf.cpp, generated
microcode) copies the pending interrupt into the next state at one point of
each instruction (`m_next_state = m_int_next_state`, just before the last
prefetch) and only gives the scheduler control back after a bus access
(`m_icount -= N; if(m_icount <= 0) ... return`). An interrupt line raised by a
timer at cycle A is therefore seen by the first instruction whose sampling
point comes after the first bus-access end >= A; equivalently the interrupt is
taken after the first instruction X with  start(X) + L(X) >= A,  where L is the
offset of the last bus-access end at or before the sampling point (0 = the
instruction start, which is the end of the previous prefetch).

This script walks every *_df handler (all paths through its gotos) and prints,
for each opcode handler, the (cycles, L, first write start or -1, bus-access
ends, data-access starts (0x8000 | t for writes)) of each of its paths, as a Python
literal that tools/m68k_irqtable.py turns into C tables:

  tools/m68k_mame_irq.py MAME_SRC_DIR > build/recomp/m68k_irqpoints.py"""
import re, sys
from pathlib import Path

def handlers(src):
    text = (src / 'm68000-sdf.cpp').read_text()
    funcs = {}
    for m in re.finditer(r'^void m68000_device::(\w+)_df\(\)[^\n]*\n\{\n(.*?)\n\}\n', text, re.S | re.M):
        funcs[m.group(1)] = m.group(2).split('\n')
    order = re.search(r's_handlers_df\[\] = \{\n(.*?)\n\};', text, re.S).group(1)
    names = re.findall(r'&m68000_device::(\w+)_df', order)
    return funcs, names

def paths(lines, sr=False):
    """[(cycles, L)] for every path; None when the handler has loops or
    data-dependent cycle counts the walk cannot follow."""
    labels = {}
    for i, l in enumerate(lines):
        m = re.match(r'^(\w+):$', l)
        if m: labels[m.group(1)] = i
    out = set(); seen = set()
    # state: line, cycles so far, bus-access ends so far, L once sampled,
    # start of the first write access
    stack = [(0, 0, (), None, -1, ())]
    while stack:
        st = stack.pop()
        if st in seen or st[1] > 400: continue   # loops: paths past 400 cycles dropped
        seen.add(st)
        i, t, ch, L, wr, acc = st
        while True:
            if i >= len(lines): raise ValueError('fell off the end')
            l = lines[i].strip()
            # (the address error and, for the immediate/move writes to SR, the privilege violation in user mode:
            # exception states, not a path of the instruction; the Neo Geo programs run in supervisor mode. The
            # other privileged handlers, reset, stop, rte and move usp, stay None: loops and returns the walk does
            # not follow)
            if l.startswith('if(m_icount <= 0) {') or l.startswith('if(m_aob & 1)') or (sr and l.startswith('if(!(m_sr & SR_S)) {')):
                if l.startswith('if(m_icount <= 0)'): ch = ch + (t,)
                d = 0
                while True:
                    d += lines[i].count('{') - lines[i].count('}')
                    i += 1
                    if d == 0: break
                continue
            m = re.match(r'^m_icount -= (\d+);$', l)
            if m: t += int(m.group(1)); i += 1; continue
            if 'm_icount' in l: raise ValueError('dynamic: ' + l)
            if 'm_next_state = m_int_next_state' in l: L = max((0,) + ch); i += 1; continue
            if 'write' in l and '_interruptible(' in l and wr < 0: wr = t
            if 'm_program.read_interruptible(' in l: acc = acc + (t,)
            if 'm_program.write_interruptible(' in l: acc = acc + (0x8000 | t,)
            m = re.match(r'^goto (\w+);$', l)
            if m: stack.append((labels[m.group(1)], t, ch, L, wr, acc)); break
            m = re.match(r'^if\((.*)\)$', l)
            if m and i + 3 < len(lines) and lines[i + 1].strip().startswith('goto'):
                # if(..) goto a; [else if(..) goto b;]... else goto c;  (the multiplications' three-way step)
                tg, j = [lines[i + 1]], i + 2
                while lines[j].strip().startswith('else if(') and lines[j + 1].strip().startswith('goto'):
                    tg.append(lines[j + 1]); j += 2
                if lines[j].strip() == 'else' and lines[j + 1].strip().startswith('goto'):
                    for g in tg + [lines[j + 1]]:
                        stack.append((labels[re.match(r'goto (\w+);', g.strip()).group(1)], t, ch, L, wr, acc))
                    break
            if l == 'return;':
                if L is None: raise ValueError('no sampling point')
                out.add((t, L, wr, ch, acc)); break
            if re.match(r'^(while|for|switch|do)\b', l): raise ValueError('loop construct: ' + l)
            i += 1
    if not out: raise ValueError('no path')
    return sorted(out)

def main():
    src = Path(sys.argv[1]) / 'src/devices/cpu/m68000'
    funcs, names = handlers(src)
    dec = (src / 'm68000-decode.cpp').read_text()
    table = [tuple(int(x, 0) for x in m) for m in re.findall(r'\{ (0x[0-9a-f]+), (0x[0-9a-f]+),\s+(\d+) \}', dec)]
    res = {}
    for name in names:
        try: res[name] = paths(funcs[name], name.endswith('_sr'))
        except (ValueError, KeyError) as e: res[name] = None
    print('# Generated by tools/m68k_mame_irq.py from MAME 0.264 src/devices/cpu/m68000')
    print('# (m68000-sdf.cpp, m68000-decode.cpp). DECODE: (value, mask, handler index);')
    print('# HANDLERS[index] = (name, [(cycles, L, write, (bus ends...), (data accesses...)), ...] or None).')
    print('DECODE = [')
    for v, m, s in table: print(f'    (0x{v:04x}, 0x{m:04x}, {s}),')
    print(']')
    print('HANDLERS = [')
    for name in names: print(f'    ({name!r}, {res[name]!r}),')
    print(']')

if __name__ == '__main__':
    main()
