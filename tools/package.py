#!/usr/bin/env python3
"""package.py <program> <folder> <content id> <keys folder> <out.pkg>: signs the program into <folder>/USRDIR/EBOOT.BIN and
packs the folder. package.py read <file.pkg> <keys folder> [out folder]: opens a package again and checks everything in it.

The same steps as PSL1GHT's make_self_npdrm (geohot, GPL-3) and pkg.py, for a machine without their libraries: the program has
the game's code in it, so it is never signed on a build server. The keys are read from PSL1GHT's own headers."""
import hashlib, hmac, os, re, struct, subprocess, sys, zlib
B = struct.Struct
def aes(mode, key, data, iv=None):
    if not data: return b''
    c = ['/usr/bin/openssl', 'enc', '-aes-128-' + mode, '-K', key.hex(), '-nopad'] + (['-iv', iv.hex()] if iv else [])
    r = subprocess.run(c, input=bytes(data), stdout=subprocess.PIPE, check=True).stdout
    if len(r) != len(data): sys.exit('the cipher returned another length')
    return r
def keys(folder):
    k = {}
    for f in ('keys.h', 'oddkeys.h'):
        for n, v in re.findall(r'u8 (\w+)\[\]\s*=\s*\{([^}]*)\}', open(os.path.join(folder, f)).read()): k[n] = bytes(int(x, 16) for x in re.findall(r'0x[0-9A-Fa-f]+', v))
    return k
def omac(key, data):
    def rol(v): n = int.from_bytes(v, 'big'); return ((n << 1 & (1 << 128) - 1) ^ (0x87 if n >> 127 else 0)).to_bytes(16, 'big')
    x = lambda a, b: bytes(p ^ q for p, q in zip(a, b))
    sub = rol(aes('ecb', key, bytes(16))); run = bytes(16); n = (len(data) - 1) // 16
    for i in range(n): run = aes('ecb', key, x(run, data[16 * i:16 * i + 16]))
    last = data[16 * n:]
    if len(last) < 16: last = (last + b'\x80').ljust(16, b'\0'); sub = rol(sub)
    return aes('ecb', key, x(x(run, last), sub))
CAP = bytes.fromhex('00000001000000300000000000000001' '40000000000000000000000000000000' '00000000000000000000000000000002')
DIG = bytes.fromhex('00000002000000400000000000000001' '627CB1808AB938E32C8C091708726A57' '9E2586E4000000000000000000000000' '00000000000000000000000000005DC0')
NUB = bytes.fromhex('00000001000000300000000000000000' '00000000000000000000000000000000' '000000000000003B0000000100002000')

def make_self(elf, cid, k, name=b'EBOOT.BIN', app=False):
    """app: an ordinary program, without a package's content block"""
    K = lambda n: k[('appold_' if app else 'npdrm_') + n]
    u = lambda f, o: struct.unpack_from('>' + f, elf, o)
    phoff, shoff = u('QQ', 32); ehsize, phsize, phnum, shsize, shnum = u('5H', 52)
    seg = []
    for i in range(phnum):
        off, _, _, size = u('4Q', phoff + i * phsize + 8); raw = elf[off:off + size]
        d = zlib.compress(raw, 9) if size else b''; mac, key, iv = os.urandom(64), os.urandom(16), os.urandom(16)
        seg.append(dict(n=i, comp=1 + bool(size), sha=hmac.new(mac, d, hashlib.sha1).digest().ljust(32, b'\0'), mac=mac, key=key, iv=iv, data=aes('ctr', key, d, iv)))
    npd = struct.pack('>4I', 0x4E504400, 1, 3, 1) + cid.encode().ljust(48, b'\0') + bytes(16)
    npd += omac(k['npdrm_omac_key3'], cid.encode().ljust(48, b'\0') + name)
    npd += omac(bytes(a ^ b for a, b in zip(k['npdrm_omac_key1'], k['npdrm_omac_key2'])), npd[:0x60])
    npd = struct.pack('>4I', 3, 0x90, 0, 0) + npd + bytes(16)
    if app: npd = b''
    ident = struct.pack('>QIIQQ', 0x1010000001000003, 0x01000002, 4 if app else 8, 0x0001000000000000, 0)
    heads = elf[:phoff + phnum * phsize]; heads += bytes(-(0x90 + len(heads)) % 16)
    pm = 0x90 + len(heads); sv = pm + 32 * phnum; cf = sv + 16; meta = cf + len(CAP + DIG) + len(npd); crypt = b''; table = []
    for s in seg: at = len(crypt) // 16; table.append((at, at + 6, at + 7)); crypt += s['sha'] + s['mac'] + s['key'] + s['iv']
    sig = meta + 64 + 32 + 48 * phnum + len(crypt) + len(NUB); start = -(-(sig + 48) // 128) * 128; at = start; pms = b''; segs = b''; body = b''
    for s, (a, b, c) in zip(seg, table):
        n = len(s['data']); pms += struct.pack('>QQ4I', at, n, s['comp'], 0, 0, 1); segs += struct.pack('>QQ8I', at, n, 2, s['n'], 2, a, 3, b, c, s['comp'])
        p = s['data'] + bytes(-n % 16); body += p; at += len(p)
    plain = struct.pack('>IIHHIQQ', 0x53434500, 2, 1, 1, meta - 32, start, len(elf))
    plain += struct.pack('>10Q', 3, 0x70, 0x90, 0x90 + phoff, at, pm, sv, cf, len(CAP + DIG + npd), 0) + ident + heads + pms + struct.pack('>4I', 1, 0, 16, 0) + CAP + DIG + npd
    if len(plain) != meta: sys.exit('the header is not as long as it says')
    info = K('keypair_d'); signed = struct.pack('>QIIIIQ', sig, 1, phnum, len(crypt) // 16, 0x30, 0) + segs + crypt + NUB
    I = lambda n: int.from_bytes(K(n), 'big')
    z = int.from_bytes(hashlib.sha1(plain + info + signed).digest(), 'big'); S = (I('R') * I('Da') + z) * pow(I('K'), I('n') - 2, I('n')) % I('n')
    signed += b'\0' + I('R').to_bytes(20, 'big') + b'\0' + S.to_bytes(20, 'big') + bytes(6)
    signed = signed.ljust(start - meta - 64, b'\0')
    return plain + K('keypair_e') + aes('ctr', info[:16], signed, info[32:48]) + body + elf[shoff:shoff + shnum * shsize]

def read_self(f, k):
    """back to the program; stops at anything that isn't as it should be"""
    u = lambda fmt, o, d=f: struct.unpack_from('>' + fmt, d, o)
    magic, _, rev, typ, esize, start, total = u('IIHHIQQ', 0); _, ih, eh, ph, sh, pm, sv, cf, cfs = u('9Q', 32)
    if magic != 0x53434500 or typ != 1: sys.exit('not a signed program')
    meta = esize + 32
    if f[meta:meta + 64] != k['npdrm_keypair_e']: sys.exit('another key')
    info = k['npdrm_keypair_d']; m = aes('ctr', info[:16], f[meta + 64:start], info[32:48]); sig, _, n, words = u('QIII', 0, m)
    kb = 32 + 48 * n; out = bytearray(total); phnum = u('H', eh + 56)[0]; hl = ph - eh + phnum * 56; out[:hl] = f[eh:eh + hl]
    for i in range(n):
        off, size, st, num, _, a, enc, b, c, comp = u('QQ8I', 32 + 48 * i, m); d = f[off:off + size]
        if u('QQ', pm + 32 * num) != (off, size) or enc != 3: sys.exit('the two lists of parts differ')
        g = lambda x, l: m[kb + 16 * x:kb + 16 * x + l]
        d = aes('ctr', g(b, 16), d, g(c, 16))
        if hmac.new(g(a + 2, 64), d, hashlib.sha1).digest() != g(a, 20): sys.exit(f'part {num}: wrong checksum')
        if comp == 2: d = zlib.decompress(d)
        o, _, _, fs = u('4Q', ph + 56 * num + 8)
        if len(d) != fs: sys.exit(f'part {num}: wrong size')
        if fs: out[o:o + fs] = d
    so, = u('Q', eh + 40); sn = u('H', eh + 60)[0]; out[so:so + 64 * sn] = f[sh:sh + 64 * sn]
    # the signature: with the published number K, its two halves have to agree
    I = lambda x: int.from_bytes(k['npdrm_' + x], 'big'); z = int.from_bytes(hashlib.sha1(f[:meta] + info + m[:sig - meta - 64]).digest(), 'big')
    r, s = (int.from_bytes(m[sig - meta - 64 + x:][:20], 'big') for x in (1, 22))
    if r != I('R') or s * I('K') % I('n') != (r * I('Da') + z) % I('n'): sys.exit('wrong signature')
    npd = f[cf + 0x70 + 16:cf + cfs]; cid = npd[16:64]
    if npd[:4] != b'NPD\0' or omac(k['npdrm_omac_key3'], cid + b'EBOOT.BIN') != npd[80:96] or omac(bytes(a ^ b for a, b in zip(k['npdrm_omac_key1'], k['npdrm_omac_key2'])), npd[:96]) != npd[96:112]: sys.exit('wrong content block')
    return bytes(out), cid.rstrip(b'\0').decode(), dict(auth=f[ih:ih + 32].hex(), caps=f[cf:cf + 0x70].hex(), sdk=f[sv:sv + 16].hex(), nub=m[sig - meta - 64 - 48:sig - meta - 64].hex(), npd=npd[:16].hex(), rev=rev)

def stream(digest, data):
    base = digest[:8] * 2 + digest[8:16] * 2 + bytes(24); sha = hashlib.sha1; n = -(-len(data) // 16)
    ks = b''.join(sha(base + i.to_bytes(8, 'big')).digest()[:16] for i in range(n))[:len(data)]
    return (int.from_bytes(data, 'big') ^ int.from_bytes(ks, 'big')).to_bytes(len(data), 'big')
META = lambda size: struct.pack('>15I', 1, 4, 3, 2, 4, 5, 3, 4, 0xE, 4, 8, 0, size, 5, 4) + struct.pack('>HH', 0x1061, 0)
def pack(folder, cid):
    items = []
    def walk(d):
        names = sorted(n for n in os.listdir(os.path.join(folder, d)) if n != '.DS_Store'); full = lambda n: os.path.join(folder, d, n)
        for n in names:
            if os.path.isfile(full(n)): items.append((os.path.join(d, n), open(full(n), 'rb').read()))
        for n in names:
            if os.path.isdir(full(n)): items.append((os.path.join(d, n), None)); walk(os.path.join(d, n))
    walk('')
    at = 32 * len(items); offs = []
    for n, _ in items: offs.append(at); at += -(-len(n.encode()) // 16) * 16
    table = names = b''; body = []; whole = hashlib.sha1()
    for (n, d), o in zip(items, offs):
        flag = 4 if d is None else 3; size = 0 if d is None else len(d)
        if n == 'USRDIR/EBOOT.BIN': flag = 1; size = ((size - 0x30 + 63) & ~63) + 0x30
        table += struct.pack('>IIQQII', o, len(n.encode()), at, size, 0x80000000 | flag, 0); names += n.encode().ljust(-(-len(n.encode()) // 16) * 16, b'\0')
        if d is not None: whole.update(d); room = -(-size // 16) * 16; body.append(d.ljust(room, b'\0')); at += room
    data = table + names + b''.join(body)
    head = lambda c, q, l: struct.pack('>6IQQQ', 0x7F504B47, 1, 0xC0, 5, 0x80, len(items), len(data) + 0x1A0, 0x140, len(data)) + c.ljust(48, b'\0') + q + l
    whole.update(head(b'', bytes(16), bytes(16))); whole.update(table + names); q = whole.digest()[:16]
    lic = bytes(a ^ b for a, b in zip(bytes(16), hashlib.sha1(q[:8] * 2 + q[8:16] * 2 + bytes(24) + b'\xff' * 8).digest()))
    h = head(cid.encode(), q, lic); return items, h, META(len(data)), q, data
def whole(h, m, q, data):
    hs = hashlib.sha1(h).digest()[3:19]; ms = hashlib.sha1(m).digest()[3:19]; pad = stream(ms, bytes(48))
    return h + hs + stream(hs, pad) + m + ms + pad + stream(q, data) + bytes(0x60)
def read(path, k, out=None):
    f = open(path, 'rb').read(); _, typ, info, _, _, n, size, off, dsize = struct.unpack_from('>6IQQQ', f)
    if size != len(f) or f[:4] != b'\x7fPKG': sys.exit('not a whole package')
    q = f[0x60:0x70]; d = stream(q, f[off:off + dsize]); r = []; print(f'package type {typ:#x}, {len(f)} bytes, {f[0x30:0x60].rstrip(bytes(1)).decode()}')
    for i in range(n):
        no, nl, o, s, fl, _ = struct.unpack_from('>IIQQII', d, 32 * i); name = d[no:no + nl].decode(); c = d[o:o + s]; r.append((name, fl & 255, c)); print(f'  {fl & 255} {s:>10} {name}')
        if name == 'USRDIR/EBOOT.BIN': prog, cid, facts = read_self(c, k); print('  signed for', cid); [print('   ', a, b) for a, b in facts.items()]
        if out and fl & 255 != 4: p = os.path.join(out, name); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(c); name == 'USRDIR/EBOOT.BIN' and open(p + '.elf', 'wb').write(prog)
    return f, r
if __name__ == '__main__':
    if sys.argv[1] == 'read': read(sys.argv[2], keys(sys.argv[3]), *sys.argv[4:5]); sys.exit()
    prog, folder, cid, kf, out = sys.argv[1:6]; k = keys(kf); elf = open(prog, 'rb').read(); s = make_self(elf, cid, k)
    back, c, _ = read_self(s, k); phoff, = struct.unpack_from('>Q', elf, 32)
    for i in range(struct.unpack_from('>H', elf, 56)[0]):
        o, _, _, n = struct.unpack_from('>4Q', elf, phoff + 56 * i + 8)
        if elf[o:o + n] != back[o:o + n]: sys.exit('the signed program differs from the one that went in')
    open(os.path.join(folder, 'USRDIR/EBOOT.BIN'), 'wb').write(s)
    items, h, m, q, data = pack(folder, cid)
    open(out, 'wb').write(whole(h, m, q, data)); print(len(items), 'entries,', os.path.getsize(out), 'bytes')
