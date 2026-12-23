#!/usr/bin/env python3
"""font.py <Roboto-Regular.ttf> <font.h>: the menu's letters as one 512 x 512 picture, four bits a dot (Apache-2.0 font)"""
import sys
from PIL import Image, ImageDraw, ImageFont
N, SIZE = 512, 42
im = Image.new('L', (N, N), 0); d = ImageDraw.Draw(im); f = ImageFont.truetype(sys.argv[1], SIZE); x = y = 2; rows = []
up, down = f.getmetrics(); high = up + down
for c in range(32, 127):
    a, w = chr(c), f.getlength(chr(c)); l, t, r, b = f.getbbox(a); wide = max(r, int(w + .99)) - min(l, 0) + 2
    if x + wide > N: x = 2; y += high + 2
    d.text((x - min(l, 0), y), a, 255, font=f); rows.append((x, y, wide - 1, round(w * 16), min(l, 0))); x += wide + 1
y += high + 4; assert y + 68 < N, y
big = Image.new('L', (256, 256), 0); q = ImageDraw.Draw(big); q.ellipse((2, 2, 253, 253), 255); q.ellipse((34, 34, 221, 221), 0); im.paste(big.resize((64, 64), Image.LANCZOS), (2, y)); d.rectangle((80, y, 95, y + 15), 255)
p = im.tobytes(); o = open(sys.argv[2], 'w')
o.write('// Made by tools/font.py from Roboto (Apache License 2.0, see ps3/licenses/Roboto.txt). x, y, width, step in 16ths, start\n')
o.write(f'enum {{ FONT_SIZE = {SIZE}, FONT_HIGH = {high}, FONT_UP = {up}, FONT_RING = {y}, FONT_ROWS = {y + 68} }};\n')
o.write('static const short font_at[95][5] = { ' + ', '.join('{ %d, %d, %d, %d, %d }' % r for r in rows) + ' };\n')
# runs: how many dots (1-16) and how strong each, a byte
out = bytearray(); v = [b >> 4 for b in p[:N * (y + 68)]]; i = 0
while i < len(v):
    j = i
    while j < len(v) and j - i < 16 and v[j] == v[i]: j += 1
    out.append((j - i - 1) << 4 | v[i]); i = j
o.write(f'static const unsigned char font_runs[{len(out)}] = {{\n')
for i in range(0, len(out), 40): o.write(','.join(map(str, out[i:i + 40])) + ',\n')
o.write('};\n'); print(len(out), y)
