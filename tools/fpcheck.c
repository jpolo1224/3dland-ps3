// fpcheck <seed> <setups>: random pixel setups, converted (ps3/src/fp.c), against 3DNewLand's software renderer.
#include "pica_sw_.c"
#undef swz
#undef prog
#undef cf
#include "fp.h"
#include "vp.h"
#include <sys/mman.h>
uint8_t *g_mem;
extern float pica_f24(uint32_t);
void pica_draw(int i) {} void pica_draw_imm(void) {} const uint32_t *pica_jump(uint32_t a, uint32_t b) { return 0; }
static uint32_t rs; static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static float uf(void) { return (rnd() & 0xffff) / 65535.f; }
static uint32_t tabs[32 * 2 * FP_TABLE_WIDTH]; static float halff(uint32_t h) { int e = h >> 10 & 31; float m = h & 1023; return (h >> 15 & 1 ? -1 : 1) * (e ? ldexpf(1024 + m, e - 25) : ldexpf(m, -24)); } static float texel[3][4], in[16][4];
static uint32_t hv(uint32_t v) { return v << 16 | v >> 16; }
// runs a fragment program from its words alone; 0: the pixel is gone, -1: not a program
static int run(const FpCode *o, float num[][4], float *out) {
    static uint32_t w[FP_WORDS]; float t[48][4], cc[4] = { 0 }; for (int i = 0; i < 48 * 4; i++) t[i / 4][i % 4] = 1e6f + i;   /* nothing may count on what was there */
    for (int i = 0; i < o->n; i++) w[i] = hv(o->w[i]);
    for (int p = 0; p < o->patches; p++) memcpy(&w[o->patch[p].word], num[o->patch[p].id], 16);
    for (int i = 0; i < o->n;) {
        uint32_t *d = w + i; float v[3][4], r[4] = { 0 }; int k = 0, op = d[0] >> 24 & 63, m = d[0] >> 9 & 15, to = d[0] >> 1 & 63;
        for (int j = 0; j < 3; j++) { uint32_t q = d[1 + j]; float *p; float kv[4]; switch (q & 3) { case 0: p = t[q >> 2 & 63]; break; case 1: p = in[d[0] >> 13 & 15]; break; case 2: k = 1; memcpy(kv, d + 4, 16); p = kv; break; default: return -1; }
            int ab = j == 0 ? d[1] >> 29 & 1 : q >> 18 & 1; for (int c = 0; c < 4; c++) { float f = p[q >> (9 + 2 * c) & 3]; if (ab) f = fabsf(f); v[j][c] = q >> 17 & 1 ? -f : f; } }
        float *a = v[0], *b = v[1], *e = v[2];
#define E(x) for (int c = 0; c < 4; c++) r[c] = (x)
        switch (op) {
        case 1: E(a[c]); break; case 2: E(a[c] * b[c]); break; case 3: E(a[c] + b[c]); break; case 4: E(a[c] * b[c] + e[c]); break; case 5: E(a[0] * b[0] + a[1] * b[1] + a[2] * b[2]); break; case 6: E(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]); break;
        case 8: E(fminf(a[c], b[c])); break; case 9: E(fmaxf(a[c], b[c])); break; case 10: E(a[c] < b[c]); break; case 11: E(a[c] >= b[c]); break; case 12: E(a[c] <= b[c]); break; case 13: E(a[c] > b[c]); break; case 14: E(a[c] != b[c]); break; case 15: E(a[c] == b[c]); break;
        case 17: E(floorf(a[c])); break; case 18: if (cc[d[1] >> 21 & 3] != 0) return 0; break; case 0x1A: E(1 / a[0]); break; case 0x1B: E(1 / sqrtf(a[0])); break;
        case 0x17: { int u = d[0] >> 17 & 15; if (u < 3) { E(texel[u][c]); } else { float x = a[0] * FP_TABLE_WIDTH - .5f, y = a[1] * 32 - .5f; if (!(fabsf(y - roundf(y)) < 1e-4f) || y < 0 || y > 24.1f || x != x) { printf("table read outside: %g %g\n", a[0], a[1]); return -1; } x = x < 0 ? 0 : x > FP_TABLE_WIDTH - 1 ? FP_TABLE_WIDTH - 1 : x; int l = x, h = l < FP_TABLE_WIDTH - 1 ? l + 1 : l; float part = x - l; const uint32_t *q = tabs + (int)roundf(y) * 2 * FP_TABLE_WIDTH; for (int c = 0; c < 4; c++) { float u = halff(q[2 * l + c / 2] >> (c & 1 ? 0 : 16) & 0xffff), v = halff(q[2 * h + c / 2] >> (c & 1 ? 0 : 16) & 0xffff); r[c] = u + (v - u) * part; } } break; }
        default: return -1;
        }
        static const float sc[8] = { 1, 2, 4, 8, 1, .5f, .25f, .125f }; for (int c = 0; c < 4; c++) { r[c] *= sc[d[2] >> 28 & 7]; if (d[0] >> 31) r[c] = clampf(r[c]); }
        for (int c = 0; c < 4; c++) if (m >> c & 1) { if (!(d[0] >> 30 & 1)) { if (to >= o->regs) return -1; t[to][c] = r[c]; } if (d[0] >> 8 & 1) cc[c] = r[c]; }
        if (d[0] & 1) { memcpy(out, t[0], 16); return i + (k ? 8 : 4) == o->n ? 1 : -1; }
        i += k ? 8 : 4;
    }
    return -1;
}
static uint32_t f16r(void) { return (rnd() & 1) << 15 | (13 + rnd() % 5) << 10 | (rnd() & 1023); }
int main(int argc, char **argv) {
    rs = 0x9E3779B9u * (atoi(argv[1]) + 1) | 1; int setups = atoi(argv[2]), lit = 0, fogged = 0, gone = 0, off1 = 0, off2 = 0, shown = 0, longest = 0, regs = 0; double worst = 0; long n = 0;
    uint32_t *r = pica_regs; g_mem = mmap(0, 1 << 20, 3, MAP_ANON | MAP_PRIVATE, -1, 0);
    for (int s = 0; s < setups; s++) {
        static const uint8_t srcs[9] = { 0, 1, 2, 3, 4, 5, 13, 14, 15 }, ops[10] = { 0, 1, 2, 3, 4, 5, 8, 9, 12, 13 }, cm[9] = { 0, 1, 2, 3, 4, 5, 6, 8, 9 }, ca[8] = { 0, 1, 2, 3, 4, 5, 8, 9 };
        memset(r, 0, 0x300 * 4); int plain = rnd() % 4, L = rnd() % 3 == 0; r[0x80] = (rnd() & 0x2007); r[0x8F] = L; 
        for (int i = 0; i < 6; i++) { int b = tev_base[i]; if (i > plain + 1 && rnd() & 1) { r[b] = 0x0fff0fff; continue; }
            for (int q = 0; q < 3; q++) { r[b] |= srcs[rnd() % 9] << 4 * q | srcs[rnd() % 9] << (16 + 4 * q); r[b + 1] |= ops[rnd() % 10] << 4 * q | (rnd() & 7) << (12 + 4 * q); }
            r[b + 2] = (rnd() % 12 ? cm[rnd() % 9] : 7) | ca[rnd() % 8] << 16; r[b + 3] = rnd(); r[b + 4] = rnd() % 3 | rnd() % 3 << 16; }
        r[0xFD] = rnd(); r[0xE0] = (rnd() & 0xff00) | (rnd() % 3 ? 0 : 5) | (rnd() & 0x10000); r[0xE1] = rnd(); r[0x104] = rnd() % 3 ? 0 : 1 | (rnd() & 7) << 4 | (rnd() & 255) << 8;
        r[0x4D] = 0xBF0000; r[0x6D] = rnd() & 1; if (!(r[0x6D])) r[0x4D] = 0xB00000 | rnd() % 0x80000;
        if (L) { lit++; r[0x1C3] = (rnd() % 9) << 4 | (rnd() & 0x4C00000C) | (rnd() % 3) << 28 | (rnd() % 4) << 22; r[0x1C3] &= ~0x04000000u; r[0x1C4] = rnd() | rnd() & 0xff00ff00; r[0x1C2] = rnd() % 8; if (rnd() & 1) r[0x1C2] &= 1; r[0x1D9] = 0x76543210; r[0x1D0] = rnd() & 0x2222222; for (int q = 0; q < 7; q++) { r[0x1D1] |= rnd() % 6 << 4 * q; static const uint8_t sc[6] = { 0, 1, 2, 3, 6, 7 }; r[0x1D2] |= sc[rnd() % 6] << 4 * q; } r[0x1C0] = rnd() & 0x7f1fc7f;
            for (int l = 0; l < 8; l++) { uint32_t *b = r + 0x140 + 16 * l; for (int c = 0; c < 4; c++) b[c] = (rnd() & 0xff) << 20 | (rnd() & 0xff) << 10 | (rnd() & 0xff); b[4] = f16r() | f16r() << 16; b[5] = f16r(); { float v[3], e = 0; for (int c = 0; c < 3; c++) { v[c] = uf() * 2 - 1; e += v[c] * v[c]; } e = 2040 / sqrtf(e + 1e-9f); int q[3]; for (int c = 0; c < 3; c++) q[c] = (int)(v[c] * e) & 0x1fff; b[6] = q[0] | q[1] << 16; b[7] = q[2]; }   /* a direction of length 1 */ b[9] = rnd() & 15; b[10] = (rnd() & 1) << 19 | (58 + rnd() % 5) << 12 | (rnd() & 4095); b[11] = (58 + rnd() % 5) << 12 | (rnd() & 4095); }
            for (int l = 0; l < 24; l++) { int v[257]; for (int i = 0; i < 256; i++) v[i] = rnd() & 4095; v[256] = v[0]; for (int i = 0; i < 256; i++) { int d = (int)roundf((v[i + 1] - v[i]) * 2047.f / 4095); light_lut[l][i] = v[i] | (d < 0 ? 0x800 | -d : d) << 12; } } }   /* a step goes to the next entry, as in the game's own */
        if (L && (r[0x1C3] >> 28 & 3) && (r[0x1C3] >> 22 & 3) < 3) r[0x80] |= 1 << (r[0x1C3] >> 22 & 3);     // a normal from a picture has that picture
        { int v[129]; for (int i = 0; i < 129; i++) v[i] = rnd() & 0x7ff; for (int i = 0; i < 128; i++) fog_lut[i] = v[i] << 13 | ((v[i + 1] - v[i]) & 0x1fff); }
        fp_tables(tabs, light_lut, fog_lut); static FpCode o; FpKey k; static float num[FPN_COUNT][4]; fp_key(&k, r); if (!fp_build(&o, &k)) { printf("NOT CONVERTED: %s\n", o.why); return 1; } fp_numbers(num, r);
        if (o.n > longest) longest = o.n; if (o.regs > regs) regs = o.regs;
        int fog = (r[0xE0] & 7) == 5; fogged += fog;
        for (int j = 0; j < 40; j++, n++) {
            C4 tex[3] = { { 0, 0, 0, 1 }, { 0, 0, 0, 1 }, { 0, 0, 0, 1 } }; for (int u = 0; u < 3; u++) if (r[0x80] >> u & 1) for (int c = 0; c < 4; c++) ((float *)&tex[u])[c] = texel[u][c] = (rnd() & 255) / 255.f;
            { int u = r[0x1C3] >> 22 & 3; if (L && (r[0x1C3] >> 28 & 3) && u < 3 && (r[0x80] >> u & 1)) { float v[3], e = 0; for (int c = 0; c < 3; c++) { v[c] = uf() * 2 - 1; e += v[c] * v[c]; } e = .4995f / sqrtf(e + 1e-9f); for (int c = 0; c < 3; c++) ((float *)&tex[u])[c] = texel[u][c] = .5f + v[c] * e; } }   /* and so is a normal from a picture */
            for (int c = 0; c < 4; c++) { in[1][c] = uf(); in[6][c] = uf() * 2 - 1; in[7][c] = uf() * 8 - 4; } float w = 1 + uf() * 9, z = -uf() * w; in[5][3] = z; in[7][3] = w;
            C4 prim = { in[1][0], in[1][1], in[1][2], in[1][3] }, lp = { 0 }, ls = { 0 }; if (L) fragment_light(in[6], in[7], tex, &lp, &ls); C4 c = run_tev(prim, tex, &lp, &ls); uint32_t at = r[0x104]; int keep = 1;
            if (at & 1) keep = cmp_func(at >> 4 & 7, (float)(int)(c.a * 255.f + .5f), (float)(at >> 8 & 255));
            if (fog) { float d = z / w * pica_f24(r[0x4D]) + pica_f24(r[0x4E]); if (!(r[0x6D] & 1)) d *= w; d = clampf(d); float f = fog_factor(d); float *q = &c.r; for (int i = 0; i < 3; i++) q[i] = f * q[i] + (1 - f) * (r[0xE1] >> 8 * i & 255) / 255.f; }
            float g[4]; int got = run(&o, num, g); if (got < 0) { printf("does not run\n"); return 1; }
            if (got != keep) { gone++; continue; } if (!keep) continue;
            double e = 0; for (int i = 0; i < 4; i++) { double x = fabs(g[i] - (&c.r)[i]); if (!(x < 9)) x = 9; if (x > e) e = x; } if (e > worst) worst = e; if (e > 1 / 255.) off1++; if (e > 4 / 255.) { off2++; if (shown++ < 4) printf("setup %d light %d (c0 %x c1 %x n %d in %x) fog %d: %g %g %g %g, not %g %g %g %g\n", s, L, r[0x1C3], r[0x1C4], r[0x1C2] + 1, r[0x1D1], fog, g[0], g[1], g[2], g[3], c.r, c.g, c.b, c.a); }
        }
    }
    printf("seed %s: %d setups (%d lit, %d with fog), %ld pixels: %d more than one step of 255 off, %d more than four, %d kept or dropped wrongly; worst %.4f; longest %d words, %d registers\n", argv[1], setups, lit, fogged, n, off1, off2, gone, worst, longest, regs); return 0;
}
