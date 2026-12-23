// The few instructions the translator leaves out, one at a time, by 3DNewLand's interpreter
// (native/runtime/interp_full.c, GPL-3.0-or-later). cpu.h, which it includes, is replaced by this.
#include "g3.h"
#define NL_NATIVE_CPU_H
typedef struct { void *user; _Bool (*write_exclusive32)(void *, u32, u32, u32), (*write_exclusive64)(void *, u32, u64, u64); } MemoryCallbacks;
typedef struct CPU { u32 r[16], n, z, cf, v, q, ge, cpsr_rest, thumb, s[32], fpscr, tls, tls_rw; u32 excl_valid, excl_addr; u64 excl_value; MemoryCallbacks mem; u32 exit, svc; } CPU;
enum { EXIT_BRANCH, EXIT_SVC, EXIT_INTERPRET, EXIT_PATCHED };
static _Bool wx32(void *u, u32 a, u32 v, u32 old) { (void)u; return __sync_bool_compare_and_swap((u32 *)P(a), old, v); }
static _Bool wx64(void *u, u32 a, u64 v, u64 old) { (void)u; if ((rd32(a) | (u64)rd32(a + 4) << 32) != old) return 0; wr32(a, (u32)v); wr32(a + 4, (u32)(v >> 32)); return 1; }
static _Bool cas(int n, u32 a, u64 old, u64 v) {
    if (n == 8) return wx64(0, a, v, old);
    if (n == 4) return wx32(0, a, (u32)v, (u32)old);
    u32 *p = P(a & ~3u), sh = (a & 3) * 8, m = (n == 2 ? 0xFFFFu : 0xFFu) << sh, was;   // the part of its word
    do { was = *(volatile u32 *)p; if ((was & m) >> sh != (u32)old) return 0; } while (!__sync_bool_compare_and_swap(p, was, (was & ~m) | (u32)v << sh));
    return 1;
}
#define __atomic_compare_exchange_n(p, e, v, ...) cas(sizeof *(p), (u32)(uintptr_t)(p), *(e), v)
#define g_mem ((u8 *)0)
#undef TR
// the instruction runs whatever its condition: the translated code has looked at that already
static u32 at_pc, at_word;
static inline u32 word_at(u32 a) { return a == at_pc ? at_word : rd32(a); }
#define rd32(a) word_at(a)
#include "../../ext/3DNewLand/native/runtime/interp_full.c"
#undef rd32
void k_step(Cpu *c, u32 pc, u32 x) {
    (void)x; CPU t; memset(&t, 0, sizeof t);
    memcpy(t.r, c->r, 60); t.r[15] = pc; t.q = c->q; t.ge = c->ge; t.cpsr_rest = 0x10; memcpy(t.s, c->s, 128);
    t.fpscr = c->fpscr; t.tls = c->tls; t.tls_rw = c->tls_rw; t.excl_valid = c->excl_addr != 0; t.excl_addr = c->excl_addr; t.excl_value = c->excl_value & 0xFFFFFFFFu;
    t.mem.write_exclusive32 = wx32; t.mem.write_exclusive64 = wx64;
    u32 w = rd32(pc); at_pc = pc; at_word = w >> 28 == 15 ? w : (w & 0x0FFFFFFF) | 0xE0000000;
    if (rt_interpret_step(&t) != STEP_OK) k_fatal("instruction %08x at %08x is not known", rd32(pc), pc);
    memcpy(c->r, t.r, 60); c->q = t.q; c->ge = t.ge; memcpy(c->s, t.s, 128); c->fpscr = t.fpscr; c->tls_rw = t.tls_rw;
    c->excl_addr = t.excl_valid ? t.excl_addr : 0; c->excl_value = t.excl_value;
}
