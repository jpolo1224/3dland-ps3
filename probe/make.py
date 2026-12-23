#!/usr/bin/env python3
"""make.py <folder with main.o small.o rsx.o> <out folder>: links the small programs, each with its own layout, signs them and
makes layout-test.pkg. Uses the same local tools as tools/link.sh and tools/pkg.sh."""
import importlib.util, os, shutil, struct, subprocess, sys
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__))); objs, out = map(os.path.abspath, sys.argv[1:3])
spec = importlib.util.spec_from_file_location('package', R + '/tools/package.py'); pk = importlib.util.module_from_spec(spec); spec.loader.exec_module(pk)
B = R + '/tools-local/ppu/bin/powerpc64-ps3-elf-'; L = R + '/out/toolkit/lib'; k = pk.keys(R + '/tools-local/sign'); CID = 'UP0001-LAYOUT001_00-0000000000000000'
LOW, STACK, SHARED = (0x100000, 0x340000), (0xFFE0000, 0x20000), (0x10000000, 0x100000); LINEAR, VRAM, SYSTEM = (0x14000000, 0x3C00000), (0x1F000000, 0x600000), (0x1FF00000, 0x90000)
ALL = [LOW, STACK, SHARED, LINEAR, VRAM, SYSTEM]; tiny = [(0xE000000 + i * 0x100000, 0x10000) for i in range(6)]
P = lambda *b: [(x, 0) for x in b]
GAME = [(b, b in (LINEAR, VRAM)) for b in ALL]      # the released 3D Land
#     what                                                        moved, blocks, other
T = {1: ('the usual layout', 0, [], {}), 2: ('the usual layout, signed as a package program', 0, [], {}), 3: ('256 KB stack', 0, [], {'stack': 0x40000}),
     4: ('program at 0x500000, data at 0x10100000', 1, [], {}), 5: ('and a block at 0x100000', 1, P(LOW), {}), 6: ('a block up to 0x10000000', 1, P(STACK), {}),
     7: ('a block at 0x10000000, before the data', 1, P(SHARED), {}), 8: ('60 MB at 0x14000000', 1, P(LINEAR), {}), 9: ('the same, for the graphics chip', 1, [(LINEAR, 1)], {}),
     10: ('blocks at 0x1F000000 and 0x1FF00000', 1, P(VRAM, SYSTEM), {}), 11: ('six small blocks', 1, P(*tiny), {}), 12: ('all, none for the graphics chip', 1, P(*ALL), {'stack': 0x40000}),
     13: ('all, everything from 0x10000000 for the graphics chip', 1, [(b, b[0] >= 0x10000000) for b in ALL], {'stack': 0x40000, 'rsx': 1}),
     14: ('12 in order of address', 1, P(*ALL), {'stack': 0x40000, 'sort': 1}), 15: ('16 in order of address', 1, GAME, {'stack': 0x40000, 'sort': 1}), 16: ('3D Land', 1, GAME, {'stack': 0x40000})}
def run(*a): r = subprocess.run(a, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True); r.returncode and sys.exit(' '.join(a)[:200] + '\n' + r.stdout[-1500:])
def script(moved, blocks, rsx):
    s = open(L + '/lv2.ld').read()
    def rep(a, b):
        nonlocal s
        if s.count(a) != 1: sys.exit('the toolkit has another layout: ' + a)
        s = s.replace(a, b)
    if moved: rep('PROVIDE (__executable_start = 0x10000); . = 0x10000 + SIZEOF_HEADERS;', 'PROVIDE (__executable_start = 0x500000); . = 0x500000 + SIZEOF_HEADERS;'); s = s.replace('ALIGN(256M)', '0x10100000', 1)
    if rsx: rep('FLAGS(0x04 | 0x00400000)', 'FLAGS(0x04400004)'); rep('FLAGS(0x02 | 0x04 | 0x00200000 | 0x00400000);', 'FLAGS(0x06600006);')
    if blocks:
        rep('\thdr_tls\t', ''.join(f'\thdr_b{i}\tPT_LOAD FLAGS({"0x06600006" if r else "0x00600006"});\n' for i, (_, r) in enumerate(blocks)) + '\thdr_tls\t')
        rep('\t/* Stabs debugging sections.  */', ''.join(f'\t.ds_b{i} {a:#x} (NOLOAD) : {{ . = {z:#x}; }} : hdr_b{i}\n' for i, ((a, z), _) in enumerate(blocks)) + '\t/* Stabs debugging sections.  */')
    return s
def finish(p, sort):
    """what the toolkit does after its link; see tools/finish.py"""
    f = bytearray(open(p, 'rb').read()); u = lambda fmt, at: struct.unpack_from('>' + fmt, f, at); f[7] = 102; shoff, = u('Q', 0x28); n, names = u('2H', 0x3C)
    sec = [u('IIQQQQIIQQ', shoff + 64 * i) for i in range(n)]; text = lambda at: f[at:f.index(b'\0', at)].decode(); by = {text(sec[names][4] + s[0]): s for s in sec}
    stub, fnid, opd = by['.lib.stub'], by['.rodata.sceFNID'], by['.opd']; at = [stub[4] + 44 * i for i in range(stub[5] // 44)]; ids = [u('I', a + 20)[0] for a in at]; end = fnid[3] + fnid[5]
    for a, i in zip(at, ids): struct.pack_into('>H', f, a + 6, (min([j for j in ids if j > i] + [end]) - i) // 4)
    for a in range(opd[4], opd[4] + opd[5] // 24 * 24, 24): c, t = u('QQ', a); struct.pack_into('>II', f, a + 16, c & 0xFFFFFFFF, t & 0xFFFFFFFF)
    ph, = u('Q', 32); m, = u('H', 56); h = [u('IIQQQQQQ', ph + 56 * i) for i in range(m)]
    if sort: load = sorted([x for x in h if x[0] == 1], key=lambda x: x[3]); h = load + [x for x in h if x[0] != 1]
    for i, x in enumerate(h): struct.pack_into('>IIQQQQQQ', f, ph + 56 * i, *x)
    open(p, 'wb').write(f); return [(x[1], x[3], x[6]) for x in h if x[0] == 1]
def link(name, objects, ld, sort=0):
    open(f'{W}/{name}.ld', 'w').write(ld); e = f'{W}/{name}.elf'
    run(B + 'ld', '--no-demangle', '--eh-frame-hdr', '--gc-sections', '-T', f'{W}/{name}.ld', '-o', e, L + '/lv2-crti.o', L + '/crtbegin.o', L + '/lv2-crt0.o', *objects, W + '/globfile.o', '-L' + L,
        '--start-group', *('-l' + x for x in 'c m rt rsx gcm_sys io sysmodule sysutil lv2 sysbase sysfs gcc'.split()), '--end-group', L + '/crtend.o', L + '/lv2-crtn.o', *([L + '/lv2-sprx.o'] if os.path.isfile(L + '/lv2-sprx.o') else []))
    run(B + 'strip', '--strip-debug', e); return finish(e, sort), open(e, 'rb').read()
W = out + '/work'; D = out + '/pkg'
for d in (W, D + '/USRDIR'): os.makedirs(d)
subprocess.run([B + 'ar', 'x', L + '/librt.a', 'globfile.o'], cwd=W, check=True); run(B + 'objcopy', '--rename-section', '.ctors.65430=.ctors.65000', W + '/globfile.o')
_, elf = link('main', [objs + '/main.o', objs + '/rsx.o'], script(0, [], 0)); open(D + '/USRDIR/EBOOT.BIN', 'wb').write(pk.make_self(elf, CID, k)); pk.read_self(pk.make_self(elf, CID, k), k)
for i, (what, moved, blocks, o) in T.items():
    words = [i, len(blocks)] + [v for b, _ in blocks for v in b]
    open(f'{W}/{i}.s', 'w').write('\t.section ".rodata.layout","a"\n\t.align 3\n\t.globl layout\nlayout:\n' + ''.join(f'\t.long {v:#x}\n' for v in words)
        + f'\t.section ".sys_proc_param","a"\n\t.align 3\n\t.long 0x20, 0x13bcc5f6, 0x9000, 0x192001, 1001, {o.get("stack", 0x100000):#x}, 0x100000, 0\n')
    run(B + 'as', '-mcell', '-a64', '-o', f'{W}/{i}.o', f'{W}/{i}.s'); seg, elf = link(f'T{i:02}', [objs + '/small.o', f'{W}/{i}.o'], script(moved, blocks, o.get('rsx')), o.get('sort'))
    for way in ('A', 'N'):
        n = f'T{i:02}{way}.SELF'
        if i == 1 and way == 'N' or i == 2 and way == 'A': continue
        open(f'{D}/USRDIR/{n}', 'wb').write(pk.make_self(elf, CID, k, n.encode(), way == 'A'))
    print(f'{i:2} {what}:', ' '.join(f'{a:x}+{z:x}{"g" if fl >> 24 else ""}' for fl, a, z in seg if z))
shutil.copy(R + '/art/ICON0.PNG', D); run('/usr/bin/python3', '-I', R + '/tools/sfo.py', D + '/PARAM.SFO', 'LAYOUT001', 'Layout test for 3D Land')
items, h, m, q, data = pk.pack(D, CID); open(out + '/layout-test.pkg', 'wb').write(pk.whole(h, m, q, data)); print(len(items), 'entries', os.path.getsize(out + '/layout-test.pkg'), 'bytes')
