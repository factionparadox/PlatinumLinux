#!/usr/bin/env python3
"""Render Jotaro: ANSI half-block art for fastfetch, and a PNG preview."""
import sys
PAL = {
 'K': (0x3A,0x2A,0x5E), 'P': (0x9A,0x86,0xE0), 'D': (0x7A,0x64,0xC8),
 'L': (0xC4,0xB6,0xF2), 'G': (0xE0,0xAE,0x2A), 'Y': (0xF5,0xD7,0x6E),
 'M': (0xF6,0xC6,0xD8), 'N': (0xC8,0x7A,0x9A), 'W': (0xFF,0xFF,0xFF),
 'B': (0x22,0x1A,0x38), 'C': (0xF0,0x9A,0xB8), 'R': (0xC0,0x39,0x2B), 'S': (0x8E,0x24,0x1A),
}
rows = [l.rstrip('\n') for l in open(sys.argv[1]) if l.strip() and not l.startswith('#')]
w = max(len(r) for r in rows)
rows = [r.ljust(w, '.') for r in rows]
if len(rows) % 2: rows.append('.' * w)
bad = [i for i, r in enumerate(rows) if len(r) != w]
assert not bad, bad

out = []
for y in range(0, len(rows), 2):
    line = ''
    for x in range(w):
        t, b = rows[y][x], rows[y+1][x]
        if t == '.' and b == '.':
            line += '\x1b[0m '
        elif t != '.' and b != '.':
            line += '\x1b[38;2;%d;%d;%dm\x1b[48;2;%d;%d;%dm▀' % (PAL[t] + PAL[b])
        elif t != '.':
            line += '\x1b[0m\x1b[38;2;%d;%d;%dm▀' % PAL[t]
        else:
            line += '\x1b[0m\x1b[38;2;%d;%d;%dm▄' % PAL[b]
    out.append(line + '\x1b[0m')
open(sys.argv[2], 'w').write('\n'.join(out) + '\n')

if len(sys.argv) > 3:
    from PIL import Image
    s = 16
    im = Image.new('RGB', (w * s, len(rows) * s), (0xE4, 0xE4, 0xE4))
    px = im.load()
    for y, r in enumerate(rows):
        for x, c in enumerate(r):
            if c in PAL:
                for i in range(s):
                    for j in range(s):
                        px[x*s+i, y*s+j] = PAL[c]
    im.save(sys.argv[3])
