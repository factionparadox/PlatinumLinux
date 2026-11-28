#!/usr/bin/env python3
"""Render Jotaro: ANSI half-block art for fastfetch, and a PNG preview."""
import sys
PAL = {
 'K': (0x2B,0x1B,0x4A), 'P': (0x6A,0x4F,0xB6), 'D': (0x4A,0x34,0x8C),
 'L': (0x9C,0x88,0xE0), 'G': (0xE0,0xAE,0x2A), 'Y': (0xF5,0xD7,0x6E),
 'M': (0xC9,0xB8,0xF0), 'N': (0x2B,0x1B,0x4A), 'W': (0xFF,0xFF,0xFF),
 'B': (0x1A,0x10,0x30), 'R': (0xC0,0x39,0x2B), 'S': (0x8E,0x24,0x1A),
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
