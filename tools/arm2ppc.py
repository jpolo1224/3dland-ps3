#!/usr/bin/env python3
"""arm2ppc.py <the PC port's tools/nl/recomp> <disc/out> <out folder> [jobs]: the game's ARM code as PowerPC assembly for the PS3.

One function per ARM function; ARM calls are real calls. What stays where:
  ARM r0-r14 -> r14-r28, always as clean 32-bit values at the edges of a block; r29 -> the thread's state (struct Cpu)
  r30 = 0x80000000: the 3DS's address a is the PS3's a + r30 (the PS3 gives a program no memory at the 3DS's own addresses)
  r31 = the stack pointer (r27) + r30, always; r3-r6 = the same for up to four other registers, within a block (moved)
  VFP s0-s21 -> f0-f21; s22-s31 stay in the state (the game hardly uses them), which leaves f22-f31 for work
  flags, only when somebody reads them: cr6 = signed (lt: N!=V, eq: Z, gt), cr7 = unsigned (lt: no carry, gt: higher),
  cr5 = lt: N, gt: V, cr1 = the last VFP comparison. cr0 is for work.
Memory is the 3DS's, kept as big-endian words: a word stands where the game has it, a byte at address ^ 3, a halfword at ^ 2.
What isn't translated here goes to the interpreter for that one instruction (arm_step)."""
import sys, json, pathlib, collections, re, struct, os
Z, S, C, H, N, V, F = 'ZSCHNVF'
USES = [{Z}, {Z}, {C}, {C}, {N}, {N}, {V}, {V}, {H}, {H}, {S}, {S}, {S}, {S}, set(), set()]   # by ARM condition
# the branch taken when the condition does NOT hold / holds: (bo-true?, cr bit)
BIT = [(1, 26), (0, 26), (0, 28), (1, 28), (1, 20), (0, 20), (1, 21), (0, 21), (1, 29), (0, 29), (0, 24), (1, 24), (1, 25), (0, 25)]
NATIVE_CTX_S, CTX_PC = 96, 60
HOOKS = {0x289464, 0x1fb0c8, 0x1fb0d0, 0x1fb0f8,   # where ps3/src/kernel.c's k_hook is asked before the instruction runs; at a function's start it may answer for it
    0x274638, 0x158cb8, 0x324338, 0x2cdd84, 0x1c5994, 0x176a98, 0x176aa4, 0x176af0, 0x18fa50, 0x31a1a8, 0x138c38, 0x276868, 0x2911e0,   # mods.c
    0x132a58, 0x1326fc, 0x130430, 0x1302c4, 0x26df3c, 0x189158, 0x27a5c4, 0x24edd0, 0x277ce4, 0x2432a0}
b = lambda w, hi, lo: w >> lo & (1 << hi - lo + 1) - 1
s16 = lambda v: (v & 0xFFFF ^ 0x8000) - 0x8000
ror = lambda v, n: (v >> n | v << 32 - n) & 0xFFFFFFFF if n else v
A = lambda r: 14 + r
def runmask(m):  # a mask rlwinm can make: (mb, me)
    if m in (0, 0xFFFFFFFF): return (0, 31) if m else None
    x = m if not (m & 1 and m >> 31) else ~m & 0xFFFFFFFF; hi = x.bit_length() - 1; lo = (x & -x).bit_length() - 1
    if x != (1 << hi + 1) - (1 << lo): return None
    return (31 - hi, 31 - lo) if x == m else ((31 - lo + 1) & 31, (31 - hi - 1) & 31)
class Todo(Exception): pass

class Fn:
    def __init__(s, an, reg, names, ext={}, ret=set()):
        s.ext, s.ret, s.far = ext, ret, len(reg.insns) > 1200; s.an, s.reg, s.names, s.o, s.dirty, s.n = an, reg, names, [], set(), 0; s.hand = set(); s.pre = []; s.fall = collections.Counter(); s.bias, s.slot = {}, 0
    def e(s, *l): s.o += l
    def lab(s): s.n += 1; return f'.L{s.reg.entry:x}_{s.n}'
    # ---- values
    def li(s, d, v):
        v &= 0xFFFFFFFF
        if v < 0x8000: s.e(f'li {d},{v}')
        elif not v & 0xFFFF and v < 0x80000000: s.e(f'lis {d},{v >> 16}')
        elif v < 0x80000000: s.e(f'lis {d},{v >> 16}', f'ori {d},{d},{v & 0xFFFF}')
        else: s.e(f'li {d},0', f'oris {d},{d},{v >> 16}'); v & 0xFFFF and s.e(f'ori {d},{d},{v & 0xFFFF}')
    def rd(s, r, pc=8):  # a register that holds ARM register r, perhaps with rubbish above 32 bits
        if r == 15: s.li(11, s.pc + pc); return 11
        return A(r)
    def clean(s, r):
        if r in s.dirty: s.e(f'clrldi {A(r)},{A(r)},32'); s.dirty.discard(r)
        return A(r)
    def wr(s, r, dirty):
        if r == 13: dirty and s.e('clrldi 27,27,32'); dirty = False; s.e('oris 31,27,0x8000')
        (s.dirty.add if dirty else s.dirty.discard)(r); s.sure.discard(r); s.bias.pop(r, None)
    def forget(s): s.sure.clear(); s.bias.clear()
    def moved(s, bs, keep=True):  # a register with bs (clean, or rubbish that nobody reads) + r30
        r = bs - 14
        if keep and r == 13: return 31
        if keep and r in s.bias: return s.bias[r]
        c = 3 + s.slot; s.slot = s.slot + 1 & 3
        for k in [k for k, v in s.bias.items() if v == c]: del s.bias[k]
        s.e(f'oris {c},{bs},0x8000')
        if keep and 0 <= r < 15: s.bias[r] = c
        return c
    X = {'lwz': 'lwzx', 'stw': 'stwx', 'lbz': 'lbzx', 'stb': 'stbx', 'lhz': 'lhzx', 'lha': 'lhax', 'sth': 'sthx', 'lfs': 'lfsx', 'stfs': 'stfsx'}
    def at(s, o, bs):  # how to reach the word at bs + o: call it before anything that branches; then word()
        if bs == A(13): return o, 31
        if bs == 'pc': s.e(f'addis 11,30,{(o + 0x8000) >> 16}'); return s16(o), 11
        if not o and bs - 14 not in s.bias: return None, bs
        return o, s.moved(bs)
    def word(s, op, d, where): o, r = where; s.e(f'{s.X[op]} {d},{r},30' if o is None else f'{op} {d},{o}({r})')
    def flush(s):
        for r in sorted(s.dirty): s.e(f'clrldi {A(r)},{A(r)},32')
        s.dirty.clear()
    # ---- operand 2: (register, None) or (None, constant); the carry of its shift goes to cr7.lt (inverted) if asked for
    def op2(s, w, t, carry=False):
        if w >> 25 & 1:
            rot = b(w, 11, 8) * 2; v = ror(w & 255, rot)
            if carry and rot: s.e('crclr 28' if v >> 31 else 'crset 28')
            return None, v, bool(rot)
        rm, ty = w & 15, b(w, 6, 5)
        if w >> 4 & 1:
            if carry: raise Todo('carry of a shift by a register')
            m, n = s.rd(rm, 12), A(b(w, 11, 8))
            if b(w, 11, 8) == 15: raise Todo('shift by pc')
            if ty == 3: s.e(f'neg {t},{n}', f'rlwnm {t},{m},{t},0,31')
            else: s.e(f'{("slw", "srw", "sraw")[ty]} {t},{m},{n}')
            s.tdirty = ty == 2; return t, None, True
        n = b(w, 11, 7); m = s.rd(rm); s.tdirty = rm in s.dirty
        if ty == 0 and n == 0: return m, None, False
        def bit(k): s.e(f'rlwinm. 0,{m},0,{31 - k},{31 - k}', 'crmove 28,2')   # C = bit k of m, so "no carry" = it is zero
        s.tdirty = False
        if ty == 0: carry and bit(32 - n); s.e(f'slwi {t},{m},{n}')
        elif ty == 1:
            carry and bit((n or 32) - 1)
            if n: s.e(f'srwi {t},{m},{n}')
            else: return None, 0, True
        elif ty == 2: carry and bit((n or 32) - 1); s.e(f'srawi {t},{m},{n or 31}'); s.tdirty = True
        elif n: carry and bit(n - 1); s.e(f'rotrwi {t},{m},{n}')
        else:
            l = s.lab(); s.e(f'srwi {t},{m},1', f'bt 28,{l}', f'oris {t},{t},0x8000', f'{l}:'); s.tdirty = False
            if carry: bit(0)
        return t, None, True
    # ---- flags
    def cmpi(s, cr, r, v, signed):
        v &= 0xFFFFFFFF; sv = v - (1 << 32) if v >> 31 else v
        if signed and -32768 <= sv < 32768: s.e(f'cmpwi {cr},{r},{sv}')
        elif not signed and v < 65536: s.e(f'cmplwi {cr},{r},{v}')
        else: s.li(12, v); s.e(f'cmp{"" if signed else "l"}w {cr},{r},12')
    def fl_sub(s, a, y, v, res, live):  # a - (y or v)
        cmp = lambda cr, sg: s.cmpi(cr, a, v, sg) if y is None else s.e(f'cmp{"" if sg else "l"}w {cr},{a},{y}')
        if live & {Z, S, V}: cmp(6, True)
        if live & {C, H}: cmp(7, False)
        if live & {N, V}: s.e(f'cmpwi 5,{res()},0'); V in live and s.e('crxor 21,24,20')
    def fl_nz(s, res, live, carried):  # after a logical operation or a multiply: V stays, C too unless the shift made it
        if live & {Z, S, H, N, V} and S in live: s.e(f'cmpwi 6,{res},0', 'crmove 0,24', 'crxor 24,0,21', 'crnor 25,24,26')
        elif live & {Z, H}: s.e(f'cmpwi 6,{res},0')
        if H in live: s.e('crnor 29,28,26')
        if N in live: s.e(f'crmove 2,21' if V in live else 'nop', f'cmpwi 5,{res},0'); V in live and s.e('crmove 21,2')
    # ---- memory
    def off(s, rn, off, t):  # (displacement, base) for the word at rn + off
        if rn == 15: return (s.pc + 8 + off) & 0xFFFFFFFF, 'pc'
        if not -32768 <= off < 32768: raise Todo('far')
        return off, s.clean(rn)
    # A word or halfword may be at any address on the 3DS; here only an aligned one can be read at once. So the address
    # is looked at first, unless it is known to be good (the stack pointer, or a register that ldm or vldr went by).
    def odd(s, d, ea, fix, reg, mask, load, name):
        l, k = s.lab(), s.lab(); s.e(f'andi. 0,{reg},{mask}'); s.bc(False, 2, l); keep = not s.reg.frame
        s.slow += [f'{l}:'] + ea + (['mflr 0'] if keep else []) + ([] if load else [f'mr 9,{d}']) + [f'bl arm_odd_{name}'] + (['mtlr 0'] if keep else []) + ([f'mr {d},10'] if load else []) + fix + [f'b {k}']
        return f'{k}:'
    def mem(s, op, d, base, disp, x, ok=True):  # a load or store of a byte (x 3) or halfword (x 2); the base register may be sp: always a multiple of 4
        if base == A(13): s.e(f'{op} {d},{disp ^ x}(31)'); return
        if base == 'pc': s.li(11, disp); base, disp = 11, 0
        t = 10
        if disp: s.e(f'addi {t},{base},{disp}', f'xori {t},{t},{x}')
        else: s.e(f'xori {t},{base},{x}')
        back = None if ok or x == 3 else s.odd(d, [f'xori {t},{t},2'], [f'exts{"h"} {d},{d}'] if op == 'lha' else [], t, 1, op[0] == 'l', 'ld2' if op[0] == 'l' else 'st2')
        s.e(f'{s.X[op]} {d},{t},30'); back and s.e(back)
    def access(s, w, kind, load, rt, rt2=None):  # single transfers: kind w b h sb sh d
        rn = b(w, 19, 16); up = w >> 23 & 1; pre = w >> 24 & 1; wb = not pre or w >> 21 & 1
        extra = b(w, 27, 25) == 0; disp = t = None
        if extra and w >> 22 & 1: disp = b(w, 11, 8) << 4 | w & 15
        elif extra: rx, t = w & 15, s.clean(w & 15) if w & 15 != 15 else None
        elif not w >> 25 & 1: disp = w & 0xFFF
        else:
            t, v, _ = s.op2(w & ~(1 << 25), 9)
            if t is None: disp = v
            elif t != 9: t = s.clean(w & 15)
        if wb and rn == 15: raise Todo('writeback to pc')
        if disp is not None: disp = disp if up else -disp
        if t is None and disp is None: raise Todo('pc as offset')
        basep = 11
        if disp is None:
            r = s.rd(rn); s.e(f'{"add 11," + str(r) + "," + str(t) if up else "subf 11," + str(t) + "," + str(r)}', 'clrldi 11,11,32'); new = 11
            if pre: at = (0, 11)
            else: at = (0, s.clean(rn))
        else:
            new = None; at = s.off(rn, disp if pre else 0, 11)
        o, bs = at; stval = None; fine = rn in (13, 15) or rn in s.sure
        if disp is not None: ok = fine and not disp & 3
        else: ok = fine and not extra and w >> 5 & 3 == 0 and b(w, 11, 7) >= 2 or not pre and fine
        same = fine and disp is not None and not disp & 3
        if not load: stval = s.rd(rt) if rt != 15 else (s.li(12, s.pc + 8), 12)[1]
        def wback():
            if not wb: return
            if new is not None: s.e(f'mr {A(rn)},11'); s.wr(rn, False)
            else: s.e(f'addi {A(rn)},{A(rn)},{disp}'); s.wr(rn, rn != 13)
        d = 12 if load and rt == 15 else A(rt) if load else stval
        late = load and wb and rt == rn
        if late: d = 12
        if kind == 'w':
            back = None
            if bs == 'pc' and not ok: s.li(11, o); o, bs = 0, 11
            where = None if o & 3 and not ok else s.at(o, bs)
            if not ok:
                if o & 3: s.e(f'addi 10,{bs},{o}')
                back = s.odd(d, [] if o & 3 else [f'addi 10,{bs},{o}'], [], 10 if o & 3 else bs, 3, load, 'ld4' if load else 'st4')
            s.word('lwz' if load else 'stw', d, where or (None, 10)); back and s.e(back)
        elif kind == 'd':
            if wb and rn in (rt, rt2): raise Todo('ldrd over its base')
            if bs == 'pc': o, c = s.at(o, bs)
            else: c = s.moved(bs)
            for r, k in ((rt, 0), (rt2, 4)): s.e(f'{"lwz" if load else "stw"} {A(r)},{o + k}({c})')
        else:
            op, x = {'b': ('lbz' if load else 'stb', 3), 'sb': ('lbz', 3), 'h': ('lhz' if load else 'sth', 2), 'sh': ('lha', 2)}[kind]
            s.mem(op, d, bs, o, x, ok or disp is not None and fine and not disp & 1)
            if kind == 'sb': s.e(f'extsb {d},{d}')
            if kind in ('sb', 'sh'): s.e(f'clrldi {d},{d},32')
        if load and rt != 15: s.wr(rt, False)
        if load and rt2 is not None: s.wr(rt2, False)
        wback()
        if wb and same and rn != 13: s.sure.add(rn)
        if late: s.e(f'mr {A(rt)},12'); s.wr(rt, False)   # the loaded value wins
    def block(s, w):
        p, u, usr, wb, load, rn, L = w >> 24 & 1, w >> 23 & 1, w >> 22 & 1, w >> 21 & 1, w >> 20 & 1, b(w, 19, 16), [i for i in range(16) if w >> i & 1]
        if usr or not L or rn == 15: raise Todo('ldm/stm form')
        n = 4 * len(L); o = (4 if p else 0) if u else -n + (0 if p else 4); bs = s.clean(rn)
        c = s.moved(bs, rn != 13 or 13 not in L)
        if load and rn in L and wb: s.e(f'mr 11,{bs}')
        for i, r in enumerate(L):
            at = f'{o + 4 * i}({c})'
            if load: s.e(f'lwz {12 if r == 15 else A(r)},{at}'); r != 15 and s.wr(r, False)
            else: v = s.rd(r) if r != 15 else (s.li(12, s.pc + 8), 12)[1]; s.e(f'stw {v},{at}')
        if wb and not (load and rn in L): s.e(f'addi {A(rn)},{A(rn)},{n if u else -n}'); s.wr(rn, rn != 13)
        elif wb: s.e(f'addi {A(rn)},11,{n if u else -n}'); s.wr(rn, True)
        if not load and wb and rn in L and rn != L[0]: raise Todo('stored base')
        if not (load and rn in L): s.sure.add(rn)
    # ---- floating point
    def fr(s, i, t):  # single register i, in t if it lives in memory
        if i < 22: return i
        s.e(f'lfs {t},{NATIVE_CTX_S + 4 * i}(29)'); return t
    def fw(s, i, t): return i if i < 22 else t
    def fdone(s, i, t): i >= 22 and s.e(f'stfs {t},{NATIVE_CTX_S + 4 * i}(29)')
    def dr(s, i, t):  # double register: its two halves are singles i*2 (low) and i*2+1
        for k in (1, 0):
            if 2 * i + k < 22: s.e(f'stfs {2 * i + k},{-8 - 4 * k}(1)')   # below the stack: nothing interrupts us there
            else: s.e(f'lwz 0,{NATIVE_CTX_S + 4 * (2 * i + k)}(29)', f'stw 0,{-8 - 4 * k}(1)')
        s.e(f'lfd {t},-12(1)'); return t
    def dw(s, i, t):
        s.e(f'stfd {t},-12(1)')
        for k in (0, 1):
            if 2 * i + k < 22: s.e(f'lfs {2 * i + k},{-8 - 4 * k}(1)')
            else: s.e(f'lwz 0,{-8 - 4 * k}(1)', f'stw 0,{NATIVE_CTX_S + 4 * (2 * i + k)}(29)')
    def vfp(s, w, live):
        dbl = b(w, 11, 8) == 11; D, Nn, M = w >> 22 & 1, w >> 7 & 1, w >> 5 & 1; fd, fn, fm = b(w, 15, 12), b(w, 19, 16), w & 15
        sd, sn, sm = fd * 2 + D, fn * 2 + Nn, fm * 2 + M; opc = (w >> 23 & 1) << 3 | b(w, 21, 20) << 1 | w >> 6 & 1; x = '' if dbl else 's'
        if dbl and opc != 15 and (D or Nn or M): raise Todo('d16')
        get = (lambda i, t: s.dr(i, t)) if dbl else s.fr
        if opc != 15:
            d, n, m = (fd, fn, fm) if dbl else (sd, sn, sm)
            if opc < 4:
                p, q = get(n, 24), get(m, 25); s.e(f'fmul{x} 26,{p},{q}'); a = get(d, 27); r = 28 if dbl else s.fw(d, 28)
                s.e({0: f'fadd{x} {r},{a},26', 1: f'fsub{x} {r},{a},26', 2: f'fsub{x} {r},26,{a}', 3: f'fneg 28,{a}'}[opc])
                if opc == 3: s.e(f'fsub{x} {r},28,26')   # (this way round for the sign of zero)
            else:
                k = {4: 'fmul', 5: 'fmul', 6: 'fadd', 7: 'fsub', 8: 'fdiv'}.get(opc)
                if not k: raise Todo('vfp')
                p, q = get(n, 24), get(m, 25); r = 28 if dbl else s.fw(d, 28); s.e(f'{k}{x} {r},{p},{q}')
                if opc == 5: s.e(f'fneg {r},{r}')
            s.dw(d, r) if dbl else s.fdone(d, r); return
        ext = fn << 1 | Nn
        if ext in (0, 1, 2, 3):
            if dbl and (D or M): raise Todo('d16')
            d, m = (fd, fm) if dbl else (sd, sm); q = get(m, 25); r = 28 if dbl else s.fw(d, 28)
            s.e(f'{("fmr", "fabs", "fneg", "fsqrt" + x)[ext]} {r},{q}'); s.dw(d, r) if dbl else s.fdone(d, r); return
        if ext in (8, 9, 10, 11):
            if F not in live: return
            if dbl and (D or M): raise Todo('d16')
            p = get(fd if dbl else sd, 24)
            if ext < 10: q = get(fm if dbl else sm, 25)
            else: q = 25; s.e('lfs 25,64(29)')   # the state's pad0: 0.0f
            s.e(f'fcmpu 1,{p},{q}'); return
        if ext == 15:
            if dbl:
                if M: raise Todo('d16')
                p = s.dr(fm, 24); r = s.fw(sd, 28); s.e(f'frsp {r},{p}'); s.fdone(sd, r)
            else:
                if D: raise Todo('d16')
                s.dw(fd, s.fr(sm, 24))
            return
        if ext in (16, 17):
            s.word_of(sm, 0); s.e('extsw 0,0' if ext == 17 else 'clrldi 0,0,32', 'std 0,-16(1)', 'lfd 24,-16(1)', 'fcfid 24,24')
            if dbl:
                if D: raise Todo('d16')
                s.dw(fd, 24)
            else: r = s.fw(sd, 28); s.e(f'frsp {r},24'); s.fdone(sd, r)
            return
        if ext == 27 or ext == 25:   # toward zero: the only one a compiler uses
            if dbl and M: raise Todo('d16')
            p = s.dr(fm, 24) if dbl else s.fr(sm, 24); l = s.lab()
            if ext == 27: s.e(f'fctiwz 25,{p}', 'stfd 25,-16(1)', 'lwz 0,-12(1)')
            else:
                s.e(f'fctidz 25,{p}', 'stfd 25,-16(1)', 'ld 0,-16(1)', 'sradi 12,0,32', 'cmpdi 0,12,0', f'beq 0,{l}', 'li 0,0', f'blt 0,{l}', 'li 0,-1', 'clrldi 0,0,32', f'{l}:')
            l2 = s.lab(); s.e(f'fcmpu 0,{p},{p}', f'bf 3,{l2}', 'li 0,0', f'{l2}:'); s.word_to(sd, 0); return
        raise Todo('vfp ext')
    def word_of(s, i, r):
        if i < 22: s.e(f'stfs {i},-16(1)', f'lwz {r},-16(1)')
        else: s.e(f'lwz {r},{NATIVE_CTX_S + 4 * i}(29)')
    def word_to(s, i, r):
        if i < 22: s.e(f'stw {r},-16(1)', f'lfs {i},-16(1)')
        else: s.e(f'stw {r},{NATIVE_CTX_S + 4 * i}(29)')
    def vmem(s, w):
        dbl = b(w, 11, 8) == 11; p, u, D, wb, load = (w >> k & 1 for k in (24, 23, 22, 21, 20)); rn, fd, imm = b(w, 19, 16), b(w, 15, 12), w & 255
        if dbl and D: raise Todo('d16')
        first = fd * 2 if dbl else fd * 2 + D
        if b(w, 24, 21) == 2:
            rt, rt2 = b(w, 15, 12), b(w, 19, 16); f = (w & 15) * 2 + (0 if dbl else w >> 5 & 1)
            if 15 in (rt, rt2) or dbl and w >> 5 & 1: raise Todo('vmov pc')
            for r, k in ((rt, f), (rt2, f + 1)):
                if load: s.word_of(k, A(r)); s.wr(r, False)
                else: s.word_to(k, A(r))
            return
        if p and not wb: n = 2 if dbl else 1; o, bs = s.off(rn, 4 * imm if u else -4 * imm, 11)
        else:
            if p == u or rn == 15: raise Todo('vldm')
            n = imm // 2 * 2 if dbl else imm; o = 0 if u else -4 * imm; bs = s.clean(rn)
            if not n or first + n > 32: raise Todo('vldm count')
        where = s.at(o, bs) if n == 1 or bs == 'pc' else (o, s.moved(bs))
        for k in range(n):
            i = first + k; at = (where[0] + 4 * k if where[0] is not None else None, where[1])
            if i < 22: s.word('lfs' if load else 'stfs', i, at)
            elif load: s.word('lwz', 0, at); s.e(f'stw 0,{NATIVE_CTX_S + 4 * i}(29)')
            else: s.e(f'lwz 0,{NATIVE_CTX_S + 4 * i}(29)'); s.word('stw', 0, at)
        if wb: s.e(f'addi {A(rn)},{A(rn)},{4 * imm if u else -4 * imm}'); s.wr(rn, rn != 13)
        s.sure.add(rn)
    # ---- leaving
    def answered(s): l = s.lab(); s.e('cmpwi 3,0', f'beq {l}'); s.leave(); s.e('blr', f'{l}:')
    def leave(s): s.reg.frame and s.e('ld 0,128(1)', 'addi 1,1,112', 'mtlr 0')
    def jump(s, t, call=False):   # to the code at a constant address outside
        n = s.names.get(t)
        if call:
            s.li(A(14), s.pc + 4); s.dirty.discard(14); s.flush()
            if n: s.e(f'bl {n}')
            else: s.li(12, t); s.e('bl arm_call_any')
        else:
            s.flush(); s.leave()
            if n: s.e(f'b {n}')
            else: s.li(12, t); s.e('b arm_jump_any')
    def byhand(s, a):   # "add lr, pc, #n" and then a jump through a register is a call: where it comes back to
        w = s.an.word(a)
        if w & 0x0FEFFFF0 not in (0x01A0F000, 0x002FFF10) and w & 0x0FFFFFF0 != 0x012FFF10 or w & 15 == 14: return None
        for x in range(a - 4, a - 36, -4):
            if x not in s.reg.insns: return None
            v = s.an.word(x)
            if v & 0x0FFFFFFF == 0x01A0E00F: return x + 8
            if v & 0x0FFFF000 == 0x028FE000: return x + 8 + ror(v & 255, b(v, 11, 8) * 2)
            if b(v, 27, 25) == 5 or b(v, 27, 25) < 2 and b(v, 15, 12) in (14, 15) or b(v, 27, 25) == 4 and v >> 14 & 1: return None
    def indirect(s, r, call):
        k = None if call else s.byhand(s.pc)
        if k:
            if r != 12: s.e(f'mr 12,{r}')
            s.flush(); s.e('bl arm_call_r12')
            return s.e(f'b .L{s.reg.entry:x}_{k:x}') if s.inside(k) else s.jump(k)
        if r != 12: s.e(f'mr 12,{r}')
        if call: s.li(A(14), s.pc + 4); s.dirty.discard(14)
        s.flush()
        if not call: s.leave()
        s.e(f'{"bl" if call else "b"} arm_{"call" if call else "jump"}_r12')
    def step(s): s.flush(); s.li(12, s.pc); s.e('bl arm_step')
    # ---- one instruction, its condition already taken care of
    def one(s, w, rec, live):
        op = b(w, 27, 25); kind = rec['kind']
        if op == 5:
            t = s.pc + 8 + ((w & 0xFFFFFF ^ 0x800000) - 0x800000) * 4
            if w >> 28 == 15: raise Todo('to thumb')
            if w >> 24 & 1: return s.jump(t, True)
            if t == s.pc + 4 and s.inside(t): return
            if s.inside(t): s.flush(); return s.e(f'b .L{s.reg.entry:x}_{t:x}')
            return s.jump(t)
        if w >> 28 == 15:
            if w & 0xFD70F000 == 0xF550F000: return
            if w == 0xF57FF01F: return s.e('li 0,0', 'stw 0,336(29)')
            raise Todo('unconditional')
        if op == 7 and w >> 24 & 1: s.flush(); s.li(12, s.pc + 4); s.li(11, w & 0xFFFFFF); return s.e('bl arm_svc')
        if op == 4:
            s.block(w)
            if w >> 20 & 1 and w >> 15 & 1:
                if b(w, 19, 16) == 13: s.flush(); s.leave(); s.e('blr')
                else: s.indirect(12, False)
            return
        if op == 2 or op == 3 and not w >> 4 & 1:
            rt = b(w, 15, 12); load = w >> 20 & 1
            if load and rt == 15 and s.table(w): return
            s.access(w, 'b' if w >> 22 & 1 else 'w', load, rt)
            if load and rt == 15:
                if b(w, 19, 16) == 13: s.flush(); s.leave(); s.e('blr')
                else: s.indirect(12, False)
            return
        if op == 3: return s.media(w)
        if op == 6 and b(w, 11, 8) in (10, 11): return s.vmem(w)
        if op == 7: return s.cop(w, live)
        if op == 0 and w & 0x90 == 0x90:
            if b(w, 7, 4) == 9: return s.mul(w, live)
            sh, load, rt = b(w, 6, 5), w >> 20 & 1, b(w, 15, 12)
            if rt == 15: raise Todo('extra pc')
            if sh == 1: return s.access(w, 'h', load, rt)
            if load: return s.access(w, 'sb' if sh == 2 else 'sh', 1, rt)
            if rt & 1 or rt == 14: raise Todo('odd ldrd')
            return s.access(w, 'd', sh == 2, rt, rt + 1)
        if op in (0, 1) and b(w, 24, 23) == 2 and not w >> 20 & 1:
            if w & 0x0FFFFFF0 == 0x012FFF10:
                if w & 15 == 14: s.flush(); s.leave(); return s.e('blr')
                return s.indirect(s.rd(w & 15), False)
            if w & 0x0FFFFFF0 == 0x012FFF30: return s.indirect(s.rd(w & 15), True)
            if w & 0x0FFF0FF0 == 0x016F0F10: d = b(w, 15, 12); s.e(f'cntlzw {A(d)},{A(w & 15)}'); return s.wr(d, False)
            if w & 0x0FFFFFFF == 0x0320F000: return
            if op == 0 and w & 0x90 == 0x80 and b(w, 24, 21) in (8, 11):   # smulXY, smlaXY (nothing in the game reads the Q flag)
                d, a, m, n = b(w, 19, 16), b(w, 15, 12), A(b(w, 11, 8)), A(w & 15)
                for t, r, top in ((11, n, w >> 5 & 1), (12, m, w >> 6 & 1)): s.e(f'srawi {t},{r},16' if top else f'extsh {t},{r}')
                if b(w, 24, 21) == 11: s.e(f'mullw {A(d)},11,12')
                else: s.e('mullw 0,11,12', f'add {A(d)},0,{A(a)}')
                return s.wr(d, True)
            raise Todo('misc')
        return s.dp(w, live)
    def inside(s, t): return t in s.reg.insns
    def table(s, w):   # ldr pc, [pc, rX, lsl #2] or add pc, pc, rX, lsl #2: a switch whose bounds were checked before it
        T = s.an.cases.get(s.pc)
        if T is None: return False
        ldr = b(w, 27, 25) == 3; first = s.pc + 8; r = A(w & 15)
        if b(w, 11, 7) != 2 or b(w, 6, 5) or b(w, 19, 16) != 15 or not (ldr or b(w, 24, 21) == 4): raise Todo('table form')
        t = [s.an.word(first + 4 * i) if ldr else first + 4 * i for i in range(len(T) if ldr else (max(T) - first) // 4 + 1)]
        l = s.lab(); s.flush(); s.e(f'lis 12,{l}@ha', f'addi 12,12,{l}@l', f'slwi 0,{r},2', 'lwzx 0,12,0', 'mtctr 0', 'bctr')
        s.tab = getattr(s, 'tab', []) + [(l, [x if s.inside(x) else None for x in t])]; return True
    def mul(s, w, live):
        o = b(w, 27, 20); d, n, rs, m = b(w, 19, 16), b(w, 15, 12), b(w, 11, 8), w & 15; flags = o & 1
        if o >> 4 == 1:   # exclusive
            if o not in (0x18, 0x19) or 15 in (d, n) or not o & 1 and m == 15: raise Todo('exclusive form')
            a = s.clean(d)
            if o & 1: s.e(f'mr 11,{a}', f'lwzx {A(n)},{a},30', 'stw 11,336(29)', f'stw {A(n)},348(29)'); return s.wr(n, False)
            l, f = s.lab(), s.lab(); x = s.clean(m)
            s.e('lwz 11,336(29)', f'cmplw 0,11,{a}', 'li 0,0', 'stw 0,336(29)', 'li 10,1', f'bne 0,{f}', 'lwz 11,348(29)', f'{l}:', f'lwarx 0,{a},30', 'cmplw 0,0,11', f'bne 0,{f}', f'stwcx. {x},{a},30', f'bne- 0,{l}', 'li 10,0', f'{f}:', f'mr {A(n)},10'); return s.wr(n, False)
        if o >> 4 or o >> 1 in (2, 3): raise Todo('swp/umaal')
        if o >> 1 == 0: s.e(f'mullw {A(d)},{A(m)},{A(rs)}'); s.wr(d, True)
        elif o >> 1 == 1: s.e(f'mullw 0,{A(m)},{A(rs)}', f'add {A(d)},0,{A(n)}'); s.wr(d, True)
        else:
            sg = o >> 2 & 1
            if flags: raise Todo('long multiply with flags')
            if sg: s.e(f'extsw 11,{A(m)}', f'extsw 12,{A(rs)}')
            else: s.e(f'clrldi 11,{A(m)},32', f'clrldi 12,{A(rs)},32')
            s.e('mulld 0,11,12')
            if o >> 1 & 1: s.e(f'clrldi 11,{A(n)},32', f'sldi 12,{A(d)},32', 'or 11,11,12', 'add 0,0,11')
            s.e(f'clrldi {A(n)},0,32', f'srdi {A(d)},0,32'); s.wr(n, False); return s.wr(d, False)
        if flags: s.fl_nz(A(d), live, False)
    def media(s, w):
        k = b(w, 27, 20); d, n, m = b(w, 15, 12), b(w, 19, 16), w & 15
        if k in (0x6A, 0x6B, 0x6E, 0x6F) and b(w, 7, 4) == 7:
            r = b(w, 11, 10) * 8; src = A(m); t = A(d) if n == 15 else 12; half = k & 1
            if k & 4: s.e(f'rlwinm {t},{src},{(32 - r) & 31},{16 if half else 24},31')
            else:
                if r: s.e(f'rotrwi 12,{src},{r}'); src = 12
                s.e(f'exts{"h" if half else "b"} {t},{src}')
            if n != 15: s.e(f'add {A(d)},{A(n)},12')
            return s.wr(d, n != 15 or not k & 4)
        if k == 0x6B and b(w, 7, 4) == 3:
            s.e(f'mr 11,{A(m)}', f'rotlwi {A(d)},11,24', f'rlwimi {A(d)},11,8,8,15', f'rlwimi {A(d)},11,8,24,31'); return s.wr(d, False)
        sh = b(w, 11, 7)
        if k == 0x68 and b(w, 5, 4) == 1:   # pkhbt, pkhtb
            if w >> 6 & 1: s.e(f'srawi 12,{A(m)},{sh or 31}', f'rlwinm 0,{A(n)},0,0,15', f'rlwimi 0,12,0,16,31', f'mr {A(d)},0')
            else: s.e(f'rlwinm 12,{A(m)},{sh},0,{31 - sh}', f'rlwinm 0,{A(n)},0,16,31', 'rlwimi 0,12,0,0,15', f'mr {A(d)},0')
            return s.wr(d, False)
        if k in (0x68, 0x6C) and b(w, 7, 4) == 7:   # sxtb16, uxtb16 and their adding forms
            r = b(w, 11, 10) * 8; s.e(f'rotrwi 11,{A(m)},{r}' if r else f'mr 11,{A(m)}')
            if k == 0x6C: s.e('rlwinm 12,11,16,24,31', 'rlwinm 11,11,0,24,31')
            else: s.e('srwi 12,11,16', 'extsb 12,12', 'extsb 11,11')
            if n != 15: s.e(f'srwi 0,{A(n)},16', 'add 12,12,0', f'add 11,11,{A(n)}')
            s.e('rlwinm 0,11,0,16,31', 'rlwimi 0,12,16,0,15', f'mr {A(d)},0'); return s.wr(d, False)
        if k in (0x6A, 0x6B, 0x6E, 0x6F) and b(w, 5, 4) == 1:   # ssat, usat
            top = b(w, 20, 16); s.e(f'srawi 11,{A(m)},{sh or 31}' if w >> 6 & 1 else f'slwi 11,{A(m)},{sh}' if sh else f'mr 11,{A(m)}'); return s.sat(d, 11, k >> 2 & 1, top)
        if k in (0x6A, 0x6E) and b(w, 7, 4) == 3:   # ssat16, usat16
            un = k >> 2 & 1; q = b(w, 19, 16); s.e(f'extsh 11,{A(m)}', f'srawi 9,{A(m)},16'); s.clamp(11, un, q); s.clamp(9, un, q)
            s.e('rlwinm 0,11,0,16,31', 'rlwimi 0,9,16,0,15', f'mr {A(d)},0'); return s.wr(d, False)
        if k == 0x70 and not w >> 7 & 1:   # smlad, smlsd, smuad, smusd
            rd, ra, rs = n, d, b(w, 11, 8); q = A(rs)
            if w >> 5 & 1: s.e(f'rotrwi 9,{q},16'); q = 9
            s.e(f'extsh 11,{A(m)}', f'extsh 12,{q}', 'mullw 0,11,12', f'srawi 11,{A(m)},16', f'srawi 12,{q},16', 'mullw 11,11,12', 'subf 0,11,0' if w >> 6 & 1 else 'add 0,0,11')
            s.e(f'add {A(rd)},0,{A(ra)}' if ra != 15 else f'mr {A(rd)},0'); return s.wr(rd, True)
        if k in (0x62, 0x66) and b(w, 7, 4) in (1, 7):   # qadd16, qsub16, uqadd16, uqsub16
            un = k >> 2 & 1; sub = b(w, 7, 4) == 7; f = (lambda t, r: s.e(f'rlwinm {t},{r},0,16,31')) if un else (lambda t, r: s.e(f'extsh {t},{r}')); g = 'srwi' if un else 'srawi'
            f(11, A(n)); f(12, A(m)); s.e('subf 11,12,11' if sub else 'add 11,11,12', f'{g} 9,{A(n)},16', f'{g} 12,{A(m)},16', 'subf 9,12,9' if sub else 'add 9,9,12')
            for t in (11, 9): s.clamp(t, un, 16 if un else 15)
            s.e('rlwinm 0,11,0,16,31', 'rlwimi 0,9,16,0,15', f'mr {A(d)},0'); return s.wr(d, False)
        raise Todo('media')
    def clamp(s, r, un, top):   # r to 0 .. 2^top-1, or to -2^top .. 2^top-1
        hi = (1 << top) - 1; lo = 0 if un else -hi - 1
        for v, c in ((hi, 1), (lo, 0)):
            l = s.lab(); s.cmpi(0, r, v, True); s.e(f'bf {c},{l}'); s.e(f'li {r},{v}') if -32768 <= v < 32768 else s.e(f'lis {r},{v >> 16}', f'ori {r},{r},{v & 0xFFFF}'); s.e(f'{l}:')
    def sat(s, d, r, un, top): s.clamp(r, un, top); s.e(f'clrldi {A(d)},{r},32'); s.wr(d, False)
    def cop(s, w, live):
        cp = b(w, 11, 8); d = b(w, 15, 12); load = w >> 20 & 1
        if cp == 15 and w >> 4 & 1:
            if not load and b(w, 19, 16) == 7: return s.e('sync') if b(w, 7, 5) in (4, 5) and w & 15 == 10 else None
            if load and b(w, 19, 16) == 13 and w & 15 == 0 and b(w, 7, 5) in (2, 3) and d != 15: s.e(f'lwz {A(d)},{228 if b(w, 7, 5) == 3 else 232}(29)'); return s.wr(d, False)
            raise Todo('cp15')
        if cp not in (10, 11): raise Todo('coprocessor')
        if not w >> 4 & 1: return s.vfp(w, live)
        o = b(w, 23, 21)
        if o == 7:
            if w & 0x0FFFFFFF == 0x0EF1FA10:
                if live & {Z, S}: s.e('mcrf 6,1'); S in live and s.e('cror 24,4,7')
                if C in live: s.e('crmove 28,4')
                if H in live: s.e('cror 29,5,7')
                if N in live: s.e('crmove 20,4')
                if V in live: s.e('crmove 21,7')
                return
            raise Todo('vfp system')
        if d == 15 or cp == 11 and (o > 1 or w >> 7 & 1) or cp == 10 and o: raise Todo('vmov form')
        i = b(w, 19, 16) * 2 + (w >> 7 & 1 if cp == 10 else o)
        if load: s.word_of(i, A(d)); s.wr(d, False)
        else: s.word_to(i, A(d))
    def dp(s, w, live):
        o, fl, n, d = b(w, 24, 21), w >> 20 & 1, b(w, 19, 16), b(w, 15, 12); logical = o in (0, 1, 8, 9, 12, 13, 14, 15); byreg = not w >> 25 & 1 and w >> 4 & 1
        if not fl: live = set()
        if d == 15 and o not in (8, 9, 10, 11):
            if fl: raise Todo('exception return')
            if o == 4 and s.table(w): return
        test = o in (8, 9, 10, 11)
        if test and not live: return
        y, v, made = s.op2(w, 9, bool(live & {C, H}) and logical); yd = y is not None and s.tdirty
        if o in (13, 15):
            x = 12 if d == 15 else A(d)
            if o == 15: v = None if v is None else ~v & 0xFFFFFFFF; y is not None and s.e(f'nor {x},{y},{y}')
            elif y is not None and y != x: s.e(f'mr {x},{y}')
            if v is not None: s.li(x, v)
            if d == 15: return (s.flush(), s.leave(), s.e('clrldi 12,28,32'), s.e('blr'))[0] if w & 0xFFF == 14 and o == 13 else s.indirect(12, False)
            s.wr(d, y is not None and (yd or o == 15)); fl and s.fl_nz(x, live, made); return
        a = s.rd(n, 12 if byreg else 8)
        if a == 11 and y == 11: s.e('mr 9,11'); y = 9; s.li(11, s.pc + 8)
        t = 12 if test or d == 15 else A(d); ad = n in s.dirty; dirty = False; k = v
        def yy():
            if y is not None: return y
            s.li(10, v); return 10
        if logical:
            if o in (0, 8, 14) and v is not None:
                m = v if o != 14 else ~v & 0xFFFFFFFF; r = runmask(m)
                if r: s.e(f'rlwinm {t},{a},0,{r[0]},{r[1]}')
                elif m < 65536: s.e(f'andi. {t},{a},{m}')
                elif not m & 65535: s.e(f'andis. {t},{a},{m >> 16}')
                else: s.li(10, m); s.e(f'and {t},{a},10')
            elif o in (1, 9, 12) and v is not None:
                q = 'xor' if o != 12 else 'or'; cur = a
                if v & 0xFFFF or not v: s.e(f'{q}i {t},{cur},{v & 0xFFFF}'); cur = t
                if v >> 16: s.e(f'{q}is {t},{cur},{v >> 16}')
                dirty = ad
            else: s.e(f'{ {0: "and", 8: "and", 1: "xor", 9: "xor", 12: "or", 14: "andc"}[o]} {t},{a},{y}'); dirty = (ad and yd) if o in (0, 8) else ad if o == 14 else ad or yd
            if t != 12: s.wr(d, dirty)
            if live: s.fl_nz(t, live, made)
        elif o in (2, 3, 10):
            if o == 3:   # reverse subtract: v - a
                if v is not None and v < 32768 and not live: s.e(f'subfic {t},{a},{v}')
                else:
                    q = yy()
                    if live: s.fl_sub(q, a, None, lambda: (s.e(f'subf 0,{a},{q}'), 0)[1], live)
                    s.e(f'subf {t},{a},{q}')
            else:
                if live: s.fl_sub(a, y, v, lambda: (s.e(f'subf 0,{yy()},{a}'), 0)[1], live)
                if o == 10: return
                if v is not None: s.addk(t, a, -v)
                else: s.e(f'subf {t},{y},{a}')
            if t != 12: s.wr(d, not (d == n == 13))
        elif o in (4, 11):
            if live & {S, C, H, V}:
                q = yy(); s.e(f'extsw 11,{a}', f'extsw 12,{q}', 'add 12,11,12', 'cmpdi 6,12,0', f'cmplw 0,12,11', 'crmove 28,1', 'crmove 0,2', 'cror 28,1,0')
                # carry: the low half came out below a. cmplw 12,11: lt = carry
                s.o[-3:] = ['crnot 28,0']
                s.e('cmpwi 0,12,0', 'crmove 26,2'); H in live and s.e('crnor 29,28,26')
                if live & {N, V}: s.e('cmpwi 5,12,0'); V in live and s.e('crxor 21,24,20')
                if o == 11: return
                s.e(f'mr {t},12'); s.wr(d, True)
            else:
                if v is not None: s.addk(t, a, v)
                else: s.e(f'add {t},{a},{y}')
                if t != 12: s.wr(d, not (d == n == 13))
                if live: Z in live and s.e(f'cmpwi 6,{t},0'); N in live and s.e(f'cmpwi 5,{t},0')
        else:   # adc sbc rsc
            q = yy(); p = a
            if o == 7: p, q = q, p
            if o != 5: k = 9 if p == 10 else 10; s.e(f'nor {k},{q},{q}'); q = k   # (p in 10: the constant, so 9 is free)
            l = s.lab(); s.e('li 0,1', f'bf 28,{l}', 'li 0,0', f'{l}:')
            if live: s.e(f'clrldi 11,{p},32', f'clrldi 12,{q},32', 'add 12,11,12', 'add 12,12,0', f'extsw 11,{p}', f'extsw 9,{q}', 'add 11,11,9', 'add 11,11,0', 'cmpdi 6,11,0', 'srdi 0,12,32', 'cmpwi 0,0,0', 'crmove 28,2', 'cmpwi 0,12,0', 'crmove 26,2', 'crnor 29,28,26', 'cmpwi 5,12,0', 'crxor 21,24,20', f'mr {t},12')
            else: s.e(f'add 11,{p},{q}', f'add {t},11,0')
            if t != 12: s.wr(d, True)
        if d == 15 and not test: s.e('clrldi 12,12,32'); s.indirect(12, False)
    def addk(s, t, a, v):
        v = (v & 0xFFFFFFFF ^ 0x80000000) - 0x80000000; lo, hi = s16(v), (v - s16(v)) >> 16
        if hi and hi != 0x8000: s.e(f'addis {t},{a},{hi}'); a = t
        elif hi: s.e(f'addis {t},{a},-32768'); a = t
        if lo or not hi: s.e(f'addi {t},{a},{lo}')
    # ---- the whole function
    def flow(s, a):  # successors inside
        r = s.reg.insns[a]; out = [t for t, th in r['targets'] if s.inside(t) and r['kind'] not in ('call',)]
        out += [t for t, _ in ()]; out += [t for t in s.an.cases.get(a, ()) if s.inside(t)]
        if not r['ends'] and s.inside(a + 4): out.append(a + 4)
        k = s.byhand(a)
        if k and s.inside(k): out.append(k); s.hand.add(k)
        return out
    def effect(s, w):  # flags read, flags written for certain
        c = w >> 28; use = set(USES[c]); op = b(w, 27, 25); d = set()
        if c == 15 or op in (5, 4, 2, 6) or op == 3: return use, d
        if op == 7:
            if w & 0x0FFFFFFF == 0x0EF1FA10: use |= {F}; d = {Z, S, C, H, N, V}
            elif w & 0x01000010 == 0 and b(w, 11, 8) in (10, 11) and w & 0x00B80040 == 0x00B00040 and b(w, 19, 16) in (4, 5): d = {F}
        elif op == 0 and w & 0x90 == 0x90:
            if b(w, 7, 4) == 9 and w >> 20 & 1 and b(w, 27, 24) == 0: d = {Z, N, S, H}; use |= {C, V}
        else:
            o, fl = b(w, 24, 21), w >> 20 & 1
            if fl:
                lg = o in (0, 1, 8, 9, 12, 13, 14, 15); d = {Z, S, C, H, N, V}
                if lg:
                    made = b(w, 11, 8) != 0 if w >> 25 & 1 else (w >> 4 & 1 or b(w, 11, 5) != 0); d = {Z, S, N, H} | ({C} if made else set()); use |= {V} | (set() if made else {C})
                    use |= {C} if w >> 25 & 1 == 0 and w & 0xFF0 == 0x60 else set()
            if o in (5, 6, 7): use |= {C}
            if not w >> 25 & 1 and w & 0xFF0 == 0x60: use |= {C}
        return use, (set() if c < 14 else d)
    def outside(s, a):  # where control goes when it leaves the function here
        r = s.reg.insns[a]; o = [t for t, th in r['targets'] if not s.inside(t) and r['kind'] != 'call']
        return o + ([a + 4] if not r['ends'] and not s.inside(a + 4) else [])
    def returns(s, a, w): return w & 0x0FFFFFFF in (0x012FFF1E, 0x01A0F00E) or b(w, 27, 25) == 4 and w >> 20 & 1 and w >> 15 & 1 or w & 0x0C10F000 == 0x0410F000
    def bc(s, y, bit, l):
        if s.far: k = s.lab(); s.e(f'{"bf" if y else "bt"} {bit},{k}', f'b {l}', f'{k}:')
        else: s.e(f'{"bt" if y else "bf"} {bit},{l}')
    def run(s, only=False):
        R = s.reg; I = sorted(R.insns); W = {a: s.an.word(a) for a in I}; eff = {a: s.effect(W[a]) for a in I}
        succ = {a: s.flow(a) for a in I}; live = {a: set() for a in I}; out = {a: set() for a in I}; work = True
        s.leaves = {a: s.outside(a) for a in I}; fixed = {a: set().union(*(s.ext.get(t, ()) for t in s.leaves[a])) | (s.ret if s.returns(a, W[a]) else set()) for a in I}
        while work:
            work = False
            for a in reversed(I):
                o = set(fixed[a]).union(*(live[t] for t in succ[a])); u, d = eff[a]
                need = set(u)
                if d or b(W[a], 27, 25) < 2:   # what a flag setter reads only matters if its result does
                    need = set(USES[W[a] >> 28]) | ({x for x in u if x not in USES[W[a] >> 28] and (b(W[a], 24, 21) in (5, 6, 7) or W[a] & 0x0FFFFFFF == 0x0EF1FA10 or (x == V and o & {S, V}) or (x == C and o & {C, H}) or W[a] & 0x02000FF0 == 0x60)})
                l = need | (o - d)
                if o != out[a] or l != live[a]: out[a], live[a] = o, l; work = True
        s.livein = live[R.entry]; s.after = [(a, live[a + 4]) for a in I if R.insns[a]['kind'] in ('call', 'icall') and s.inside(a + 4) and live[a + 4]]
        if only: return
        targets = {t for a in I for t in succ[a] if t != a + 4 or R.insns[a]['kind'] == 'table_add'} | {R.entry} | s.hand
        targets |= {t for a in I for t in s.an.cases.get(a, ())}
        calls = any(a in HOOKS or R.insns[a]['kind'] in ('call', 'icall', 'svc') or W[a] >> 24 & 15 == 11 or s.byhand(a) for a in I)
        for attempt in range(2):
            R.frame = calls or attempt; s.o = []; s.slow = []; s.sure = set(); s.dirty = set(); s.bias = {}; s.tab = []; s.fall.clear()
            if s.body(I, W, out, targets) or R.frame: break
        name = s.names[R.entry]; head = [f'.globl {name}', f'.long {R.entry}', f'{name}:'] + (['mflr 0', 'std 0,16(1)', 'stdu 1,-112(1)'] if R.frame else [])
        if I[0] != R.entry: head.append(f'b .L{R.entry:x}_{R.entry:x}')
        tail = []
        s.cases = [f'.L{R.entry:x}_{x:x}' for x in sorted({x for l, t in s.tab for x in t if x is not None})]
        for l, t in s.tab: tail += [f'{l}:'] + [f'.long {f".L{R.entry:x}_{x:x}" if x is not None else "arm_bad_case"}' for x in t]
        return head + s.o + s.slow + tail
    def body(s, I, W, out, targets):
        skip = None; cond = 14; ok = True
        def close():
            nonlocal skip
            if skip: s.flush(); s.e(f'{skip}:'); skip = None; s.forget()
        for k, a in enumerate(I):
            w = W[a]; s.pc = a; c = w >> 28; rec = s.reg.insns[a]
            if a in targets: close(); s.flush(); s.forget(); s.e(f'.L{s.reg.entry:x}_{a:x}:')
            if a in HOOKS: close(); s.flush(); s.li(12, a); s.e('bl arm_hook'); s.forget(); (a == s.reg.entry or a in s.names) and s.answered()   # also where the function before it runs on into it
            if skip and c != cond: close()
            plain_b = b(w, 27, 24) == 10 and c < 14; t = a + 8 + ((w & 0xFFFFFF ^ 0x800000) - 0x800000) * 4 if plain_b else 0
            if plain_b and t == a + 4 and s.inside(t): pass
            elif plain_b and s.inside(t) and not skip:
                s.flush(); y, bit = BIT[c]; s.bc(y, bit, f'.L{s.reg.entry:x}_{t:x}')
            else:
                if c < 14 and not skip: s.flush(); skip = s.lab(); cond = c; y, bit = BIT[c]; s.bc(not y, bit, skip)
                n = len(s.o); m = len(s.slow); dd = set(s.dirty)
                try: s.one(w, rec, out[a])
                except Todo as x: del s.o[n:], s.slow[m:]; s.dirty = dd; s.fall[str(x)] += 1; ok = False; s.step()
                if any(x.startswith('bl ') for x in s.o[n:]): s.forget()
                if skip and (s.effect(w & 0x0FFFFFFF | 0xE0000000)[1] or a + 4 in targets): close()
            nxt = I[k + 1] if k + 1 < len(I) else None
            if not rec['ends'] and nxt != a + 4 or rec['ends'] and c < 14 and nxt != a + 4:
                close(); s.flush()
                if s.inside(a + 4): s.e(f'b .L{s.reg.entry:x}_{a + 4:x}')
                else: s.jump(a + 4)
        close(); return ok

def main():
    T, disc, outd = map(pathlib.Path, sys.argv[1:4]); T = T.resolve(); jobs = int(sys.argv[4]) if len(sys.argv) > 4 else 8; sys.path.insert(0, str(T))
    import analyze
    class Region: pass
    code = (disc / 'code.bin').read_bytes(); an = analyze.Analyzer(code, json.loads((disc / 'layout.json').read_text())); an.extra_files = []; an.run(); an.cases = {a: [t for t, _ in T] for (a, th), T in an.table_targets.items()}
    import generate
    names = {e: f'F_{e:x}' for e, th in an.entries if not th and (e, False) in an.insns}; E = sorted(names); outd.mkdir(parents=True, exist_ok=True)
    # which flags each function takes from its caller or hands back: small and rare, found first
    pids, info = [], {}
    for j in range(jobs):
        p = os.fork()
        if p: pids.append(p); continue
        o = {}
        for e in E[j::jobs]:
            fn = Fn(an, generate.build_region(an, e, False), names); fn.run(True)
            o[e] = (sorted(fn.livein), [x for l in fn.leaves.values() for x in l], [(next((t for t, _ in fn.reg.insns[a]['targets']), None), sorted(l)) for a, l in fn.after])
        json.dump(o, open(outd / f'flags{j}.json', 'w')); os._exit(0)
    if [p for p in pids if os.waitpid(p, 0)[1]]: sys.exit('a part failed')
    for j in range(jobs): info.update({int(k): v for k, v in json.load(open(outd / f'flags{j}.json')).items()})
    ext = {e: set(v[0]) for e, v in info.items() if v[0]}; ret = {}; into = collections.defaultdict(set)
    for e, v in info.items():
        for t in v[1]: into[t].add(e)
        for t, l in v[2]: ret.setdefault(t, set()).update(l)
    queue = set(ret) | {e for t in ext for e in into[t]}
    while queue:
        e = queue.pop()
        if e not in info: continue
        fn = Fn(an, generate.build_region(an, e, False), names, ext, ret.get(e, set())); fn.run(True)
        if fn.livein != ext.get(e, set()): ext[e] = set(fn.livein); queue |= into[e]
        for t, l in [(next((t for t, _ in fn.reg.insns[a]['targets']), None), l) for a, l in fn.after]:
            if not l <= ret.get(t, set()): ret.setdefault(t, set()).update(l); queue.add(t)
        if e in ret:   # a function that ends in a jump to another returns that one's flags
            for t in info[e][1]:
                if not ret[e] <= ret.get(t, set()): ret.setdefault(t, set()).update(ret[e]); queue.add(t)
    pids = []
    for j in range(jobs):
        p = os.fork()
        if p: pids.append(p); continue
        fall, flags, cases = collections.Counter(), [], []
        with open(outd / f'game{j}.s', 'w') as f, open(outd / f'game{j}.list', 'w') as g:
            f.write('.text\n.align 4\n' + ('.globl game_code_start\ngame_code_start:\n' if j == 0 else ''))
            for e in E[len(E) * j // jobs:len(E) * (j + 1) // jobs]:
                fn = Fn(an, generate.build_region(an, e, False), names, ext, ret.get(e, set())); f.write('\n'.join(fn.run()) + '\n'); fall += fn.fall; cases += fn.cases
                g.write(f'{e:x} ' + ' '.join(f'{a:x}' for a in sorted(fn.reg.insns)) + '\n')
                if fn.livein: flags.append(('entry', f'{e:x}', ''.join(sorted(fn.livein))))
                flags += [('call', f'{a:x}', ''.join(sorted(l))) for a, l in fn.after]
            f.write('.globl game_code_end\ngame_code_end:\n' if j == jobs - 1 else '')
            f.write('.section .rodata.game_cases,"a"\n.align 3\n' + ''.join(f'.long {c},0\n' for c in cases))
        json.dump([fall.most_common(), flags], open(outd / f'game{j}.json', 'w')); os._exit(0)
    bad = [p for p in pids if os.waitpid(p, 0)[1]]
    if bad: sys.exit('a part failed')
    fall, flags = collections.Counter(), []
    for j in range(jobs): a, c = json.load(open(outd / f'game{j}.json')); fall += collections.Counter(dict(a)); flags += c
    # the functions by address, for the runtime and for an emulator's compiler; the sum it knows the right version by
    h = 0
    for (w,) in struct.iter_unpack('<I', code[:0x2A2000]): h = ((h << 5 | h >> 27) & 0xFFFFFFFF) ^ w
    (outd / 'tables.s').write_text('.section .rodata.game_functions,"a"\n.align 3\n.globl game_functions\ngame_functions:\n' + ''.join(f'.long F_{e:x},0\n' for e in E)
        + f'.section .rodata,"a"\n.align 3\n.globl game_function_count\ngame_function_count: .long {len(E)}\n.globl game_code_sum\ngame_code_sum: .long {h}\n')
    print(len(E), 'functions; left to the interpreter:', sum(fall.values()), fall.most_common(25)); print('functions that take flags:', len(ext), 'that return them:', {hex(k) if k else k: ''.join(sorted(v)) for k, v in ret.items()})
if __name__ == '__main__': main()
