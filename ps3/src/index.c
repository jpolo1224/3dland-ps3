// A draw's list of corners: which there are, and the list for the RSX. A PS3 reads 16-bit numbers one by one slowly, and it
// had been done twice for each draw; here eight at a time, once.
#ifdef INDEX_TEST
#include INDEX_TEST
#else
#include "g3.h"
#include <altivec.h>
#endif
#include "index.h"
typedef vector unsigned short H; typedef vector unsigned char B; typedef vector unsigned int U;
enum { MOST = 65536 };
static u16 kept[MOST + 32] __attribute__((aligned(16)));
// The numbers from `at`, one after the other as the PS3 has them; 0: too many. The 3DS's memory is kept as words in the PS3's
// order, so the two halves of each change places.
const u16 *index_read(u32 at, u32 n, int wide, u32 *least, u32 *most) {
    if (n > MOST) return 0;
    u32 lo = ~0u, hi = 0, i = 0; u16 *to = kept;
    if (!wide || at & 1) for (; i < n; i++) { u32 q = wide ? rd16(at + 2 * i) : rd8(at + i); to[i] = q; if (q < lo) lo = q; if (q > hi) hi = q; }
    else {
        u32 lead = (16 - (at & 15) & 15) / 2; if (lead > n) lead = n;
        to = kept + (8 - lead & 7);                    // so that both sides are at multiples of 16 from here on
        for (; i < lead; i++) { u32 q = rd16(at + 2 * i); to[i] = q; if (q < lo) lo = q; if (q > hi) hi = q; }
        if (n - i >= 8) {
            const U by = vec_splat_u32(-16); H a = vec_splat_u16(-1), b = vec_splat_u16(0);
            for (; n - i >= 8; i += 8) { __builtin_prefetch(P(at + 2 * i + 256)); H v = (H)vec_rl(vec_ld(0, (const u32 *)P(at + 2 * i)), by); a = vec_min(a, v); b = vec_max(b, v); vec_st(v, 0, to + i); }
            u16 x[8] __attribute__((aligned(16))), y[8] __attribute__((aligned(16))); vec_st(a, 0, x); vec_st(b, 0, y);
            for (int k = 0; k < 8; k++) { if (x[k] < lo) lo = x[k]; if (y[k] > hi) hi = y[k]; }
        }
        for (; i < n; i++) { u32 q = rd16(at + 2 * i); to[i] = q; if (q < lo) lo = q; if (q > hi) hi = q; }
    }
    *least = lo; *most = hi; return to;
}
// For who wants them as whole words. `to` is at a multiple of 16 and has room for up to seven more
void index_words(u32 *to, const u16 *from, u32 n) {
    const H none = vec_splat_u16(0); const B by = vec_lvsl(0, from);
    for (u32 i = 0; i < n; i += 8) { H v = vec_perm(vec_ld(0, from + i), vec_ld(15, from + i), by); vec_st((U)vec_mergeh(none, v), 0, to + i); vec_st((U)vec_mergel(none, v), 16, to + i); }
}
// Counted from the least; `to` as above
void index_send(u16 *to, const u16 *from, u32 n, u32 least) {
    u16 l[8] __attribute__((aligned(16))); l[0] = least; const H off = vec_splat(vec_ld(0, l), 0); const B by = vec_lvsl(0, from);
    for (u32 i = 0; i < n; i += 8) vec_st(vec_sub(vec_perm(vec_ld(0, from + i), vec_ld(15, from + i), by), off), 0, to + i);
}
