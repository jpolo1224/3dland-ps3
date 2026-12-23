// Bytes in the 3DS's order and ordinary buffers.
#include "g3.h"
void g_put(u32 to, const void *from, u32 n) { const u8 *p = from; while (n--) wr8(to++, *p++); }
void g_get(void *to, u32 from, u32 n) { u8 *p = to; while (n--) *p++ = (u8)rd8(from++); }
void g_swap_words(u32 at, u32 n) {
    u32 *p = P(at), *end = p + n / 4;
    for (; p + 8 <= end; p += 8) {
        u32 a, b, c, d, e, f, g, h;
        __asm__("lwbrx %0,0,%8; lwbrx %1,%9,%8; lwbrx %2,%10,%8; lwbrx %3,%11,%8; lwbrx %4,%12,%8; lwbrx %5,%13,%8; lwbrx %6,%14,%8; lwbrx %7,%15,%8"
                : "=&r"(a), "=&r"(b), "=&r"(c), "=&r"(d), "=&r"(e), "=&r"(f), "=&r"(g), "=&r"(h)
                : "b"(p), "b"(4L), "b"(8L), "b"(12L), "b"(16L), "b"(20L), "b"(24L), "b"(28L) : "memory");
        p[0] = a; p[1] = b; p[2] = c; p[3] = d; p[4] = e; p[5] = f; p[6] = g; p[7] = h;
    }
    for (; p < end; p++) *p = __builtin_bswap32(*p);
}
void g_copy(u32 to, u32 from, u32 n) {
    if (!((to | from) & 3)) { memmove(P(to), P(from), n & ~3u); to += n & ~3u; from += n & ~3u; n &= 3; }
    while (n--) wr8(to++, rd8(from++));
}
