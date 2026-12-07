#!/usr/bin/env python3
# Turns the classic Mac OS 'CURS' resources in classic-mac-cursors' src/*.rez
# into PNGs and xcursorgen configs, the same way upstream's render-curs.rb
# does (black where the cursor's bit is set, white where only the mask is,
# clear elsewhere; 16px, and 32/64px scaled up pixel for pixel), without
# needing Ruby and ImageMagick in the image.
import re, sys, struct, zlib, os

out = sys.argv[1]

def png(path, px, size):
    raw = b''
    for y in range(size):
        raw += b'\0' + b''.join(bytes(px[y * size + x]) for x in range(size))
    def chunk(t, d):
        c = t + d
        return struct.pack('>I', len(d)) + c + struct.pack('>I', zlib.crc32(c) & 0xffffffff)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', size, size, 8, 6, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))

def render(name, data):
    data = re.sub(r'[\s$"]', '', data)
    img, mask, hs = data[:64], data[64:128], data[128:136]
    # a Mac Point is (v, h): the row first, then the column
    hy, hx = int(hs[0:4], 16), int(hs[4:8], 16)
    ib = ''.join('{:016b}'.format(int(img[i:i + 4], 16)) for i in range(0, 64, 4))
    mb = ''.join('{:016b}'.format(int(mask[i:i + 4], 16)) for i in range(0, 64, 4))
    base = [(0, 0, 0, 255) if ib[i] == '1' else (255, 255, 255, 255) if mb[i] == '1' else (0, 0, 0, 0)
            for i in range(256)]
    delay = ' 30' if re.search(r'-\d\d$', name) else ''
    conf = ''
    for s in (16, 32, 64):
        k = s // 16
        px = [base[(y // k) * 16 + x // k] for y in range(s) for x in range(s)]
        os.makedirs(f'{out}/{s}x{s}', exist_ok=True)
        png(f'{out}/{s}x{s}/{name}.png', px, s)
        conf += f'{s} {hx * k} {hy * k} {s}x{s}/{name}.png{delay}\n'
    with open(f'{out}/{re.sub(r"-[0-9][0-9]$", "", name)}.config', 'a') as f:
        f.write(conf)

for path in sys.argv[2:]:
    text = open(path, 'rb').read().decode('utf-8', 'replace').replace('\r\n', '\n').replace('\r', '\n')
    text = re.sub(r'\s*/\*.*?\*/', '', text)
    for _id, name, data in re.findall(r"data\s+'CURS'\s+\((-?\d+),\s+\"([^\"]*)\"[^)]*\)\s+{([^}]*)};", text):
        render(name, data)
