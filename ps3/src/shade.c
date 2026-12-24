// After 3DNewLand's native/runtime/pica_sw.c (GPL-3.0-or-later). Plain C, checked on the Mac (tools/shadecheck.c).
#include "shade.h"
#include "pica.h"
#include <math.h>
#include <string.h>
#ifdef TEX_CHECK
extern uint8_t *g_mem;
static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, g_mem + a, 4); return v; } static uint32_t rd16(uint32_t a) { uint16_t v; memcpy(&v, g_mem + a, 2); return v; } static uint32_t rd8(uint32_t a) { return g_mem[a]; }
static float rdf(uint32_t a) { float v; memcpy(&v, g_mem + a, 4); return v; }
static uint32_t pa_to_va(uint32_t p) { return p >= 0x20000000u ? p - 0x20000000u + 0x14000000u : p >= 0x18000000u && p < 0x18600000u ? p - 0x18000000u + 0x1F000000u : p; }
#else
#include "g3.h"
#endif
#define R pica.reg
typedef struct { float in[16][4], out[16][4], r[16][4]; int ax, ay, al, cx, cy; } Vs;
uint32_t shade_seen[3];
static struct { uint32_t va; uint8_t stride, type, n, to, at; uint16_t off; } from[48]; static int nfrom, nattr; static float usual[16][4];
void shade_begin(void) {
    uint32_t lo = R[0x201], hi = R[0x202]; nattr = (hi >> 28) + 1; nfrom = 0;
    for (int a = 0; a < 16; a++) { static const float d[4] = { 0, 0, 0, 1 }; memcpy(usual[a], a < 12 && a < nattr && hi >> (16 + a) & 1 ? pica.fixed[a] : d, 16); }
    for (int l = 0; l < 12; l++) {
        uint32_t cl = R[0x204 + 3 * l], ch = R[0x205 + 3 * l], n = ch >> 28, o = 0, base = pa_to_va(((R[0x200] & 0x1fffffff) << 3) + R[0x203 + 3 * l]);
        for (uint32_t k = 0; k < n && k < 12; k++) {
            uint32_t c = k < 8 ? cl >> 4 * k & 15 : ch >> 4 * (k - 8) & 15; if (c >= 12) { o = ((o + 3) & ~3u) + (c - 11) * 4; continue; }
            uint32_t f = c < 8 ? lo >> 4 * c & 15 : hi >> 4 * (c - 8) & 15, t = f & 3, m = (f >> 2) + 1, z = t < 2 ? 1 : t == 2 ? 2 : 4; o = (o + z - 1) & ~(z - 1);
            if (c < (uint32_t)nattr && nfrom < 48) { from[nfrom].va = base + o; from[nfrom].at = l; from[nfrom].off = o; from[nfrom].stride = ch >> 16 & 255; from[nfrom].type = t; from[nfrom].n = m; from[nfrom++].to = c; }
            o += m * z;
        }
    }
}
static inline float mul(float a, float b) { return a == 0 || b == 0 ? 0 : a * b; }      // 0 times anything is 0
static void src(const Vs *s, uint32_t i, uint32_t sel, int neg, int rel, float o[4]) {
    static const float one[4] = { 1, 1, 1, 1 }; const float *v;
    if (i < 16) v = s->in[i]; else if (i < 32) v = s->r[i - 16]; else { int c = (int)i - 32 + (rel == 1 ? s->ax : rel == 2 ? s->ay : rel == 3 ? s->al : 0); if (c >= 0 && c < 96) { v = pica.cf[c]; shade_seen[c >> 5] |= 1u << (c & 31); } else v = one; }
    for (int k = 0; k < 4; k++) { float x = v[sel >> (6 - 2 * k) & 3]; o[k] = neg ? -x : x; }
}
static int cond(const Vs *s, uint32_t w) { int x = s->cx == (int)(w >> 25 & 1), y = s->cy == (int)(w >> 24 & 1), op = w >> 22 & 3; return op == 0 ? x || y : op == 1 ? x && y : op == 2 ? x : y; }
static int compare(float a, float b, int op) { return op == 0 ? a == b : op == 1 ? a != b : op == 2 ? a < b : op == 3 ? a <= b : op == 4 ? a > b : op == 5 ? a >= b : 0; }
static int run(Vs *s, uint32_t pc, uint32_t end, int depth) {       // 1: the end, 2: out of a loop
    if (depth > 8) return 1;
    while (pc < end && pc < 4096) {
        uint32_t w = pica.prog[pc], op = w >> 26; float a[4], b[4], c[4], o[4], t; int all = 0;
        if (op < 0x20 || op >= 0x2e) {
            uint32_t d, to;
            if (op >= 0x30) {
                int i = op < 0x38, rel = w >> 22 & 3; d = pica.swz[w & 31]; to = w >> 24 & 31;
                src(s, w >> 17 & 31, d >> 5 & 255, d >> 4 & 1, 0, a); src(s, i ? w >> 12 & 31 : w >> 10 & 127, d >> 14 & 255, d >> 13 & 1, i ? 0 : rel, b); src(s, i ? w >> 5 & 127 : w >> 5 & 31, d >> 23 & 255, d >> 22 & 1, i ? rel : 0, c);
                for (int k = 0; k < 4; k++) o[k] = mul(a[k], b[k]) + c[k];
            } else {
                int i = op >= 0x18 && op <= 0x1b, rel = w >> 19 & 3; d = pica.swz[w & 127]; to = w >> 21 & 31; t = 0;
                src(s, i ? w >> 14 & 31 : w >> 12 & 127, d >> 5 & 255, d >> 4 & 1, i ? 0 : rel, a); src(s, i ? w >> 7 & 127 : w >> 7 & 31, d >> 14 & 255, d >> 13 & 1, i ? rel : 0, b);
                switch (op) {
                case 0x00: for (int k = 0; k < 4; k++) o[k] = a[k] + b[k]; break;
                case 0x01: case 0x02: case 0x03: case 0x18: t = mul(a[0], b[0]) + mul(a[1], b[1]) + mul(a[2], b[2]); if (op == 2) t += mul(a[3], b[3]); else if (op != 1) t += b[3]; all = 1; break;
                case 0x04: case 0x19: o[0] = 1; o[1] = mul(a[1], b[1]); o[2] = a[2]; o[3] = b[3]; break;
                case 0x05: t = exp2f(a[0]); all = 1; break;
                case 0x06: t = log2f(a[0]); all = 1; break;
                case 0x07: o[0] = fmaxf(a[0], 0); o[1] = fmaxf(a[1], 0); o[2] = a[2]; o[3] = fminf(fmaxf(a[3], -127.9961f), 127.9961f); s->cx = a[0] >= 0; s->cy = a[1] >= 0; break;
                case 0x08: for (int k = 0; k < 4; k++) o[k] = mul(a[k], b[k]); break;
                case 0x09: case 0x1a: for (int k = 0; k < 4; k++) o[k] = a[k] >= b[k]; break;
                case 0x0a: case 0x1b: for (int k = 0; k < 4; k++) o[k] = a[k] < b[k]; break;
                case 0x0b: for (int k = 0; k < 4; k++) o[k] = floorf(a[k]); break;
                case 0x0c: for (int k = 0; k < 4; k++) o[k] = a[k] > b[k] ? a[k] : b[k]; break;
                case 0x0d: for (int k = 0; k < 4; k++) o[k] = a[k] < b[k] ? a[k] : b[k]; break;
                case 0x0e: t = 1 / a[0]; all = 1; break;
                case 0x0f: t = 1 / sqrtf(a[0]); all = 1; break;
                case 0x12: if (d & 8) s->ax = (int)a[0]; if (d & 4) s->ay = (int)a[1]; pc++; continue;
                case 0x13: memcpy(o, a, 16); break;
                case 0x2e: case 0x2f: s->cx = compare(a[0], b[0], w >> 24 & 7); s->cy = compare(a[1], b[1], w >> 21 & 7); pc++; continue;
                default: pc++; continue;
                }
                if (all) o[0] = o[1] = o[2] = o[3] = t;
            }
            float *q = to < 16 ? s->out[to] : s->r[to - 16]; for (int k = 0; k < 4; k++) if (d >> (3 - k) & 1) q[k] = o[k];
            pc++; continue;
        }
        uint32_t to = w >> 10 & 0xfff, n = w & 255; int bit = R[0x2B0] >> (w >> 22 & 15) & 1, r;
        switch (op) {
        case 0x22: return 1;
        case 0x20: return 2;
        case 0x23: if (cond(s, w)) return 2; pc++; break;
        case 0x24: case 0x25: case 0x26: if (op == 0x24 || (op == 0x25 ? cond(s, w) : bit)) if (run(s, to, to + n, depth + 1) == 1) return 1; pc++; break;
        case 0x27: case 0x28: r = (op == 0x27 ? bit : cond(s, w)) ? run(s, pc + 1, to, depth + 1) : run(s, to, to + n, depth + 1); if (r) return r; pc = to + n; break;
        case 0x29: { uint32_t u = R[0x2B1 + (w >> 22 & 3)]; s->al = u >> 8 & 255; for (int i = 0; i <= (int)(u & 255); i++) { r = run(s, pc + 1, to + 1, depth + 1); if (r == 1) return 1; if (r == 2) break; s->al += (int8_t)(u >> 16); } pc = to + 1; break; }
        case 0x2c: pc = cond(s, w) ? to : pc + 1; break;
        case 0x2d: pc = bit == !(n & 1) ? to : pc + 1; break;
        default: pc++;
        }
    }
    return 0;
}
static inline uint32_t turn(uint32_t x, int n) { return x << n | x >> (32 - n); }
static void add(Mark *m, const uint32_t *w, uint32_t n) { uint32_t a = m->a, b = m->b; while (n--) { a = turn(a, 5) + *w++; b = turn(b ^ a, 11) + a * 5; } m->a = a; m->b = b; }
Mark shade_mark(uint32_t first, uint32_t n, int sent, const uint32_t *ids, uint32_t count, const uint32_t seen[3]) {
    static uint32_t version = ~0u; static Mark code; if (version != pica.prog_version) { version = pica.prog_version; code = (Mark){ 1, 2 }; add(&code, pica.prog, 4096); add(&code, pica.swz, 128); }
    Mark m = code; uint32_t w[4] = { sent ? count | 1u << 31 : count, R[0x2BA] & 0xffff, R[0x2BD], R[0x4F] & 7 }; add(&m, w, 4); add(&m, seen, 3); add(&m, &R[0x2B0], 5); add(&m, &R[0x2BB], 2); add(&m, &R[0x50], 7);
    for (int r = 0; r < 96; r++) if (seen[r >> 5] >> (r & 31) & 1) add(&m, (const uint32_t *)pica.cf[r], 4);
    if (sent) { int k = (R[0x242] & 15) + 1; if (k > 12) k = 12; w[0] = k; add(&m, w, 1); for (uint32_t i = 0; i < count; i++) add(&m, (const uint32_t *)pica_imm[i], 4 * k); return m; }
    add(&m, &R[0x201], 2); add(&m, (const uint32_t *)usual, 4 * (nattr < 16 ? nattr : 16));
    for (int l = 0; l < 12; l++) {
        uint32_t ch = R[0x205 + 3 * l], st = ch >> 16 & 255; if (!(ch >> 28)) continue; add(&m, &R[0x204 + 3 * l], 2);
        uint32_t at = pa_to_va(((R[0x200] & 0x1fffffff) << 3) + R[0x203 + 3 * l]) + first * st, most = 0; for (int i = 0; i < nfrom; i++) if (from[i].at == l) { uint32_t e = from[i].off + from[i].n * 4; if (e > most) most = e; }
        if (!most) continue; uint32_t end = (at + (n - 1) * st + most + 3) & ~3u; at &= ~3u;
#ifdef TEX_CHECK
        for (; at < end; at += 4) { w[0] = rd32(at); add(&m, w, 1); }
#else
        add(&m, P(at), (end - at) / 4);
#endif
    }
    if (ids) for (uint32_t i = 0; i < count; i++) { w[0] = ids[i] - first; add(&m, w, 1); }
    return m;
}
static void finish(Vs *s, float pos[4], float uv[2]) {
    run(s, R[0x2BA] & 0xffff, 4096, 0); float m[32] = { 0 }; m[3] = 1; int n = R[0x4F] & 7;
    for (int i = 0, o = 0; i < 16 && o < n; i++) if (R[0x2BD] >> i & 1) { for (int c = 0; c < 4; c++) m[R[0x50 + o] >> 8 * c & 31] = s->out[i][c]; o++; }
    memcpy(pos, m, 16); uv[0] = m[12]; uv[1] = m[13];
}
void shade_vertex(uint32_t index, float pos[4], float uv[2]) {
    float a[16][4]; memcpy(a, usual, sizeof a);
    for (int i = 0; i < nfrom; i++) {
        uint32_t p = from[i].va + index * from[i].stride; float v[4] = { 0, 0, 0, 1 };
        for (int k = 0; k < from[i].n; k++) v[k] = from[i].type == 0 ? (float)(int8_t)rd8(p + k) : from[i].type == 1 ? (float)rd8(p + k) : from[i].type == 2 ? (float)(int16_t)rd16(p + 2 * k) : rdf(p + 4 * k);
        memcpy(a[from[i].to], v, 16);
    }
    Vs s; memset(&s, 0, sizeof s); uint64_t perm = R[0x2BB] | (uint64_t)R[0x2BC] << 32; for (int i = 0; i < nattr; i++) memcpy(s.in[perm >> 4 * i & 15], a[i], 16);
    finish(&s, pos, uv);
}
void shade_sent(uint32_t i, float pos[4], float uv[2]) {
    Vs s; memset(&s, 0, sizeof s); uint64_t perm = R[0x2BB] | (uint64_t)R[0x2BC] << 32; int m = (R[0x242] & 15) + 1; if (m > 12) m = 12;
    for (int a = 0; a < m; a++) memcpy(s.in[perm >> 4 * a & 15], pica_imm[i][a], 16);
    finish(&s, pos, uv);
}
