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
void tex_decode(uint32_t *to, uint32_t va, int fmt, uint32_t w, uint32_t h) {
    order(w, h);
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
