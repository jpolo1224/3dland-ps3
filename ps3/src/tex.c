// Follows 3DNewLand's native/runtime/pica_sw.c (GPL-3.0-or-later). Plain C, checked on the Mac.
#include "tex.h"
#ifdef TEX_CHECK
extern uint8_t *g_mem;
static uint32_t rd32(uint32_t a) { return *(uint32_t *)(g_mem + a); } static uint32_t rd16(uint32_t a) { return *(uint16_t *)(g_mem + a); } static uint32_t rd8(uint32_t a) { return g_mem[a]; }
#else
#include "g3.h"
#endif
const uint8_t tex_bits[14] = { 32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8 };
static const int mod[8][2] = { { 2, 8 }, { 5, 17 }, { 9, 29 }, { 13, 42 }, { 18, 60 }, { 24, 80 }, { 33, 106 }, { 47, 183 } };
static uint32_t spread(uint32_t v) { v = (v | v << 8) & 0xff00ff; v = (v | v << 4) & 0xf0f0f0f; v = (v | v << 2) & 0x33333333; return (v | v << 1) & 0x55555555; }
// where texel x, y is: the bits of both interleaved as far as the smaller side goes, then the rest of the larger
static uint32_t col[1024], row[1024];
static void order(uint32_t w, uint32_t h) {
    uint32_t s = w < h ? w : h, l = 0; while (1u << l < s) l++;
    for (uint32_t x = 0; x < w; x++) col[x] = spread(x & (s - 1)) | (x >> l) << 2 * l;
    for (uint32_t y = 0; y < h; y++) row[h - 1 - y] = spread(y & (s - 1)) << 1 | (y >> l) << 2 * l;     // row 0 of memory is the top one
}
#define GREY(v) ((uint32_t)(v) * 0x10101u)
static uint32_t c8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static void etc(uint32_t a, int alpha, uint32_t c[16]) {
    uint32_t a0 = 0, a1 = 0; if (alpha) { a0 = rd32(a); a1 = rd32(a + 4); a += 8; }
    uint32_t lo = rd32(a), hi = rd32(a + 4), pal[2][4]; int flip = hi & 1, diff = hi >> 1 & 1;
    for (int s = 0; s < 2; s++) {
        int v[3]; for (int i = 0; i < 3; i++) {
            if (diff) { int q = hi >> (27 - 8 * i) & 31; if (s) q += ((int)(hi >> (24 - 8 * i) & 7) ^ 4) - 4; v[i] = q << 3 | (q >> 2 & 7); }
            else v[i] = (hi >> ((s ? 24 : 28) - 8 * i) & 15) * 17;
        }
        const int *m = mod[s ? hi >> 2 & 7 : hi >> 5 & 7]; int d[4] = { m[0], m[1], -m[0], -m[1] };
        for (int i = 0; i < 4; i++) pal[s][i] = c8(v[0] + d[i]) << 16 | c8(v[1] + d[i]) << 8 | c8(v[2] + d[i]);
    }
    for (int k = 0; k < 16; k++) { uint32_t al = alpha ? ((k < 8 ? a0 : a1) >> 4 * (k & 7) & 15) * 17 : 255; c[k] = pal[flip ? (k & 3) >= 2 : k >= 8][(lo >> k & 1) | (lo >> (k + 16) & 1) << 1] | al << 24; }
}
// ---- the same four texels at a time. A block of 4 x 4 is 16 texels in a row for the RSX, a tile of 8 x 8 is 64 of them
#ifdef __PPU__
#include <altivec.h>
#undef bool
#undef vector
typedef __vector unsigned char V;
#define V_LOAD(p) vec_ld(0, (const unsigned char *)(p))
#define V_STORE(v, p) vec_st(v, 0, (unsigned char *)(p))
#define V_ADDS(a, b) vec_adds(a, b)
#define V_SUBS(a, b) vec_subs(a, b)
#define V_OR(a, b) vec_or(a, b)
#define V_PICK(a, m) vec_perm(a, a, m)
#define V_WORD(v, n) ((V)vec_splat((__vector unsigned int)(v), n))
#else
#include <arm_neon.h>
typedef uint8x16_t V;
#define V_LOAD(p) vld1q_u8((const uint8_t *)(p))
#define V_STORE(v, p) vst1q_u8((uint8_t *)(p), v)
#define V_ADDS(a, b) vqaddq_u8(a, b)
#define V_SUBS(a, b) vqsubq_u8(a, b)
#define V_OR(a, b) vorrq_u8(a, b)
#define V_PICK(a, m) vqtbl1q_u8(a, m)
#define V_WORD(v, n) vreinterpretq_u8_u32(vdupq_laneq_u32(vreinterpretq_u32_u8(v), n))
#endif
#define A16 __attribute__((aligned(16)))
static uint32_t brighter[8][4] A16, darker[8][4] A16, left_alpha[256][4] A16, right_alpha[256][4] A16;
static uint8_t pick[256][16] A16;       // which of a half's four colours each of four texels takes
static void tables(void) {
    static int made; if (made) return; made = 1;
    for (int m = 0; m < 8; m++) for (int i = 0; i < 2; i++) { brighter[m][i] = mod[m][i] * 0x10101u; darker[m][i + 2] = mod[m][i] * 0x10101u; }
    for (int k = 0; k < 256; k++) {     // texels 0 and 2 are the left column's, 1 and 3 the right one's; 0 and 1 the row further on in the block
        left_alpha[k][0] = right_alpha[k][1] = (uint32_t)(k >> 4) * 17 << 24; left_alpha[k][2] = right_alpha[k][3] = (uint32_t)(k & 15) * 17 << 24;
        for (int t = 0; t < 4; t++) { int bit = (t & 1) * 2 + (t < 2), c = (k >> bit & 1) | (k >> (bit + 4) & 1) << 1; for (int i = 0; i < 4; i++) pick[k][4 * t + i] = 4 * c + i; }
    }
}
// what the plain processor finds out of a block, some blocks ahead of the vector unit: what was just written is slow to load
typedef struct { uint32_t base[4]; uint8_t m[2], flip, key[4], a[8], none[1]; } Block;
#define KEY(at) ((lo >> (at) & 3) | (lo >> ((at) + 2) & 0xC) | (lo >> ((at) + 12) & 0x30) | (lo >> ((at) + 14) & 0xC0))
static int read_block(Block *b, uint32_t va, int alpha) {
    uint32_t top = 0xff000000u;
    if (alpha) { uint32_t a0 = rd32(va), a1 = rd32(va + 4); va += 8; top = 0; b->a[0] = a0; b->a[1] = a0 >> 8; b->a[2] = a0 >> 16; b->a[3] = a0 >> 24; b->a[4] = a1; b->a[5] = a1 >> 8; b->a[6] = a1 >> 16; b->a[7] = a1 >> 24; }
    uint32_t lo = rd32(va), hi = rd32(va + 4), one, two;
    if (hi & 2) {
        uint32_t q = hi >> 3 & 0x1f1f1f00u, d = hi & 0x07070700u; one = q; two = (q | 0x20202000u) + d - ((d & 0x04040400u) << 1);     // 5 bits each, and 3 with a sign
        if ((two & 0x60606000u) != 0x20202000u) return 0;       // past the range: no picture has it
        two &= 0x1f1f1f00u;
        one = one << 3 | (one >> 2 & 0x07070700u); two = two << 3 | (two >> 2 & 0x07070700u);
    } else { one = hi >> 4 & 0x0f0f0f00u; two = hi & 0x0f0f0f00u; one |= one << 4; two |= two << 4; }
    b->base[0] = one >> 8 | top; b->base[1] = two >> 8 | top; b->m[0] = hi >> 5 & 7; b->m[1] = hi >> 2 & 7; b->flip = hi & 1;
    b->key[0] = KEY(2); b->key[1] = KEY(10); b->key[2] = KEY(0); b->key[3] = KEY(8); return 1;
}
static void write_block(uint32_t *to, const Block *b, int alpha) {
    const V base = V_LOAD(b->base), one = V_SUBS(V_ADDS(V_WORD(base, 0), V_LOAD(brighter[b->m[0]])), V_LOAD(darker[b->m[0]])), two = V_SUBS(V_ADDS(V_WORD(base, 1), V_LOAD(brighter[b->m[1]])), V_LOAD(darker[b->m[1]]));
    // four texels each: rows 3 and 2 of the block on the left and on the right, then rows 1 and 0
    V q0 = V_PICK(b->flip ? two : one, V_LOAD(pick[b->key[0]])), q1 = V_PICK(two, V_LOAD(pick[b->key[1]])), q2 = V_PICK(one, V_LOAD(pick[b->key[2]])), q3 = V_PICK(b->flip ? one : two, V_LOAD(pick[b->key[3]]));
    if (alpha) {
        q0 = V_OR(q0, V_OR(V_LOAD(left_alpha[b->a[1]]), V_LOAD(right_alpha[b->a[3]]))); q1 = V_OR(q1, V_OR(V_LOAD(left_alpha[b->a[5]]), V_LOAD(right_alpha[b->a[7]])));
        q2 = V_OR(q2, V_OR(V_LOAD(left_alpha[b->a[0]]), V_LOAD(right_alpha[b->a[2]]))); q3 = V_OR(q3, V_OR(V_LOAD(left_alpha[b->a[4]]), V_LOAD(right_alpha[b->a[6]])));
    }
    V_STORE(q0, to); V_STORE(q1, to + 4); V_STORE(q2, to + 8); V_STORE(q3, to + 12);
}
static void blocks(uint32_t *to, uint32_t va, int alpha, uint32_t w, uint32_t h) {
    static Block some[32] A16; static uint32_t *where[32]; int n = 0; tables();
    for (uint32_t ty = 0; ty < h; ty += 8) for (uint32_t tx = 0; tx < w; tx += 8) {
        uint32_t *tile = to + col[tx] + row[ty + 7];        // its block at the left of rows 7 to 4 comes first, then the one right of it, then rows 3 to 0
        for (int s = 0; s < 4; s++, va += alpha ? 16 : 8) { 
            uint32_t *at = tile + 16 * (s ^ 2); if (read_block(&some[n], va, alpha)) { where[n++] = at; continue; }
            uint32_t c[16]; etc(va, alpha, c); for (int k = 0; k < 16; k++) at[(k >> 2 & 1) | (~k & 1) << 1 | (k >> 3 & 1) << 2 | (~k >> 1 & 1) << 3] = c[k];
        }
        if (n > 28) { for (int i = 0; i < n; i++) write_block(where[i], &some[i], alpha); n = 0; }
    }
    for (int i = 0; i < n; i++) write_block(where[i], &some[i], alpha);
}
#define TILES(step, body) for (uint32_t ty = 0; ty < h; ty += 8) for (uint32_t tx = 0; tx < w; tx += 8) { uint32_t *tile = to + col[tx] + row[ty + 7], v, o; for (uint32_t t = 0; t < 64; t += step) { body } }
#define ONE(size, get, make) TILES(1, v = get; va += size; make; tile[t ^ 0x2A] = o;)
#define TWO(make) TILES(2, v = rd8(va); va++; { uint32_t both = v; v = both & 15; make; tile[t ^ 0x2A] = o; v = both >> 4; make; tile[(t + 1) ^ 0x2A] = o; })
static void tiles(uint32_t *to, uint32_t va, int fmt, uint32_t w, uint32_t h) {
    switch (fmt) {
    case 0: ONE(4, rd32(va), o = v >> 8 | v << 24) break;
    case 1: ONE(3, rd8(va + 2) << 16 | rd8(va + 1) << 8 | rd8(va), o = 0xff000000u | v) break;
    case 2: ONE(2, rd16(va), o = (0u - (v & 1)) << 24 | (v >> 11) * 255 / 31 << 16 | (v >> 6 & 31) * 255 / 31 << 8 | (v >> 1 & 31) * 255 / 31) break;
    case 3: ONE(2, rd16(va), o = 0xff000000u | (v >> 11) * 255 / 31 << 16 | (v >> 5 & 63) * 255 / 63 << 8 | (v & 31) * 255 / 31) break;
    case 4: ONE(2, rd16(va), o = (v & 15) * 17 << 24 | (v >> 12) * 17 << 16 | (v >> 8 & 15) * 17 << 8 | (v >> 4 & 15) * 17) break;
    case 5: ONE(2, rd16(va), o = v << 24 | GREY(v >> 8)) break;
    case 6: ONE(2, rd16(va), o = 0xff000000u | (v & 0xffff) << 8) break;
    case 7: ONE(1, rd8(va), o = 0xff000000u | GREY(v)) break;
    case 8: ONE(1, rd8(va), o = v << 24) break;
    case 9: ONE(1, rd8(va), o = (v & 15) * 17 << 24 | GREY((v >> 4) * 17)) break;
    case 10: TWO(o = 0xff000000u | GREY(v * 17)) break;
    default: TWO(o = v * 17 << 24) break;
    }
}
static void plain(uint32_t *to, uint32_t va, int fmt, uint32_t w, uint32_t h);
void tex_decode(uint32_t *to, uint32_t va, int fmt, uint32_t w, uint32_t h) {
    order(w, h);
    if (w < 8 || h < 8 || ((uintptr_t)to & 15)) plain(to, va, fmt, w, h);
    else if (fmt >= 12) blocks(to, va, fmt == 13, w, h);
    else tiles(to, va, fmt, w, h);
}
// textures smaller than a tile
static void plain(uint32_t *to, uint32_t va, int fmt, uint32_t w, uint32_t h) {
    if (fmt >= 12) {
        for (uint32_t ty = 0; ty < h; ty += 8) for (uint32_t tx = 0; tx < w; tx += 8) for (int s = 0; s < 4; s++, va += fmt == 13 ? 16 : 8) {
            uint32_t c[16], bx = tx + (s & 1) * 4, by = ty + (s >> 1) * 4; etc(va, fmt == 13, c);
            for (int k = 0; k < 16; k++) if (bx + (k >> 2) < w && by + (k & 3) < h) to[col[bx + (k >> 2)] + row[by + (k & 3)]] = c[k];
        }
        return;
    }
    uint32_t i = 0;
    for (uint32_t ty = 0; ty < h; ty += 8) for (uint32_t tx = 0; tx < w; tx += 8) for (int t = 0; t < 64; t++, i++) {
        uint32_t x = tx + ((t & 1) | (t >> 1 & 2) | (t >> 2 & 4)), y = ty + ((t >> 1 & 1) | (t >> 2 & 2) | (t >> 3 & 4)), v, o; if (x >= w || y >= h) continue;
        switch (fmt) {
        case 0: v = rd32(va + 4 * i); o = v >> 8 | v << 24; break;
        case 1: v = va + 3 * i; o = 0xff000000u | rd8(v + 2) << 16 | rd8(v + 1) << 8 | rd8(v); break;
        case 2: v = rd16(va + 2 * i); o = (v & 1) * 0xff000000u | (v >> 11) * 255 / 31 << 16 | (v >> 6 & 31) * 255 / 31 << 8 | (v >> 1 & 31) * 255 / 31; break;
        case 3: v = rd16(va + 2 * i); o = 0xff000000u | (v >> 11) * 255 / 31 << 16 | (v >> 5 & 63) * 255 / 63 << 8 | (v & 31) * 255 / 31; break;
        case 4: v = rd16(va + 2 * i); o = (v & 15) * 17 << 24 | (v >> 12) * 17 << 16 | (v >> 8 & 15) * 17 << 8 | (v >> 4 & 15) * 17; break;
        case 5: v = rd16(va + 2 * i); o = v << 24 | GREY(v >> 8); break;
        case 6: v = rd16(va + 2 * i); o = 0xff000000u | (v & 0xffff) << 8; break;
        case 7: o = 0xff000000u | GREY(rd8(va + i)); break;
        case 8: o = rd8(va + i) << 24; break;
        case 9: v = rd8(va + i); o = (v & 15) * 17 << 24 | GREY((v >> 4) * 17); break;
        case 10: v = rd8(va + i / 2) >> 4 * (i & 1) & 15; o = 0xff000000u | GREY(v * 17); break;
        default: v = rd8(va + i / 2) >> 4 * (i & 1) & 15; o = v * 17 << 24; break;
        }
        to[col[x] + row[y]] = o;
    }
}
