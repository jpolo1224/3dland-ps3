#!/usr/bin/env python3
"""finish.py <linked program> <out>: what the PS3 toolkit does after its link (sprxlinker), and the
list of places in the game's code that are reached by a jump through a register, for an emulator's compiler."""
import struct, sys
src, out = sys.argv[1:3]
f = bytearray(open(src, 'rb').read())
u = lambda fmt, at: struct.unpack_from('>' + fmt, f, at)
if f[:4] != b'\x7fELF' or f[4] != 2 or f[5] != 2: sys.exit('not a PS3 program')
f[7] = 102  # the PS3's system
shoff, = u('Q', 0x28); shentsize, shnum, shstr = u('3H', 0x3A)
sec = []
for i in range(shnum):
    name, typ, flags, addr, off, size, link, info, align, ent = u('IIQQQQIIQQ', shoff + i * shentsize)
    sec.append([name, typ, addr, off, size, link])
names = sec[shstr][3]
def text(at): return f[at:f.index(b'\0', at)].decode()
by = {text(names + s[0]): s for s in sec}
def need(n):
    if n not in by: sys.exit('no section ' + n)
    return by[n]
need('.sys_proc_prx_param')
# imports: how many functions of each library
stub, fnid = need('.lib.stub'), need('.rodata.sceFNID')
at = [stub[3] + i * 44 for i in range(stub[4] // 44)]
ids = [u('I', a + 20)[0] for a in at]; end = fnid[2] + fnid[4]
for a, i in zip(at, ids): struct.pack_into('>H', f, a + 6, (min([j for j in ids if j > i] + [end]) - i) // 4)
# function descriptors: the short form the system reads
opd = need('.opd'); tocs = {}
for a in range(opd[3], opd[3] + opd[4] // 24 * 24, 24):
    code, toc = u('QQ', a); struct.pack_into('>II', f, a + 16, code & 0xFFFFFFFF, toc & 0xFFFFFFFF); tocs[toc] = tocs.get(toc, 0) + 1
toc = max(tocs, key=tocs.get)
sym = need('.symtab'); strings = sec[sym[5]][3]; want = {'game_functions', 'game_function_count', 'game_cases', 'game_cases_end'}; find = {}
for a in range(sym[3], sym[3] + sym[4], 24):
    n, _, _, _, v, _ = u('IBBHQQ', a); s = text(strings + n) if n else ''
    if s in want: find[s] = v
def where(v):
    for s in sec:
        if s[1] == 1 and s[2] <= v < s[2] + s[4]: return s[3] + v - s[2]
    sys.exit('address not in the file')
n = u('I', where(find['game_function_count']))[0]; cases = (find['game_cases_end'] - find['game_cases']) // 8
for start, k in ((where(find['game_functions']), n), (where(find['game_cases']), cases)):
    for i in range(k): struct.pack_into('>I', f, start + 8 * i + 4, toc)
open(out, 'wb').write(f)
print(f'{len(at)} libraries, {opd[4] // 24} functions, {len(tocs)} table(s) of contents, {n} functions and {cases} cases of the game listed; {len(f) / 1e6:.1f} MB')
