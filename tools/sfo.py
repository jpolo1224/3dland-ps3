#!/usr/bin/env python3
"""sfo.py <out> <id> <title>: the PARAM.SFO of a game on the PS3's hard drive."""
import struct, sys
out, ident, title = sys.argv[1:4]
S = lambda s, n: (0x0204, (s.encode() + b'\0'), n); I = lambda v: (0x0404, struct.pack('<I', v), 4)
v = {'APP_VER': S('01.02', 8), 'ATTRIBUTE': I(0), 'BOOTABLE': I(1), 'CATEGORY': S('HG', 4), 'LICENSE': S('Homebrew. The game comes from your own copy.', 512),
     'PARENTAL_LEVEL': I(0), 'PS3_SYSTEM_VER': S('01.8000', 8), 'RESOLUTION': I(63), 'SOUND_FORMAT': I(1), 'TITLE': S(title, 128), 'TITLE_ID': S(ident, 16), 'VERSION': S('01.02', 8)}
keys = b''; data = b''; index = b''
for k in sorted(v):
    f, d, n = v[k]; index += struct.pack('<HHIII', len(keys), f, len(d), n, len(data)); keys += k.encode() + b'\0'; data += d.ljust(n, b'\0')
keys = keys.ljust(-(-len(keys) // 4) * 4, b'\0'); a = 20 + len(index)
open(out, 'wb').write(struct.pack('<4sIIII', b'\0PSF', 0x101, a, a + len(keys), len(v)) + index + keys + data)
