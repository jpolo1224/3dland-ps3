// After 3DNewLand's native/runtime/pica_sw.c (GPL-3.0-or-later). Plain C, checked on the Mac (tools/shadecheck.c).
#include "shade.h"
#include "pica.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
// The library's fmaxf, fminf and floorf hand each number over by way of memory, some 250 cycles a call on a PS3
static inline float most_of(float a, float b) { return b > a ? b : a; }
static inline float least_of(float a, float b) { return b < a ? b : a; }
static inline float down(float x) { if (!(x > -4e6f && x < 4e6f)) return floorf(x); float n = (x + 12582912.f) - 12582912.f; return n > x ? n - 1 : n; }
#ifdef TEX_CHECK
extern uint8_t *g_mem;
static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, g_mem + a, 4); return v; } static uint32_t rd16(uint32_t a) { uint16_t v; memcpy(&v, g_mem + a, 2); return v; } static uint32_t rd8(uint32_t a) { return g_mem[a]; }
static float rdf(uint32_t a) { float v; memcpy(&v, g_mem + a, 4); return v; }
static uint32_t pa_to_va(uint32_t p) { return p >= 0x20000000u ? p - 0x20000000u + 0x14000000u : p >= 0x18000000u && p < 0x18600000u ? p - 0x18000000u + 0x1F000000u : p; }
#else
#include "g3.h"
#endif
#include "four.h"
#define R pica.reg
typedef struct { float in[16][4], out[16][4], r[16][4]; int ax, ay, al, cx, cy; } Vs;
uint32_t shade_seen[3];
typedef struct { uint32_t va; uint8_t stride, type, n, to, at; uint16_t off; } From; static From from[48]; static int nfrom, nattr; static float usual[16][4]; static float start[16][4]; static int plain /* the short way will do */, plan_ok(void); static uint32_t plan_in(void);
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
    shade_program(); plain = 0; if (!plan_ok()) return;
    uint64_t perm = R[0x2BB] | (uint64_t)R[0x2BC] << 32; uint32_t had = 0; for (int i = 0; i < nattr && i < 16; i++) { int q = perm >> 4 * i & 15; if (had >> q & 1) return; had |= 1u << q; }
    memset(start, 0, sizeof start); for (int i = 0; i < nattr; i++) memcpy(start[perm >> 4 * i & 15], usual[i], 16);
    int n = 0; for (int i = 0; i < nfrom; i++) if (plan_in() >> (perm >> 4 * from[i].to & 15) & 1) from[n++] = from[i]; nfrom = n; plain = 1;
}
static int compare(float a, float b, int op) { return op == 0 ? a == b : op == 1 ? a != b : op == 2 ? a < b : op == 3 ? a <= b : op == 4 ? a > b : op == 5 ? a >= b : 0; }
static inline float mul(float a, float b) { return a == 0 || b == 0 ? 0 : a * b; }      // 0 times anything is 0
static void src(const Vs *s, uint32_t i, uint32_t sel, int neg, int rel, float o[4]) {
    static const float one[4] = { 1, 1, 1, 1 }; const float *v;
    if (i < 16) v = s->in[i]; else if (i < 32) v = s->r[i - 16]; else { int c = (int)i - 32 + (rel == 1 ? s->ax : rel == 2 ? s->ay : rel == 3 ? s->al : 0); if (c >= 0 && c < 96) { v = pica.cf[c]; shade_seen[c >> 5] |= 1u << (c & 31); } else v = one; }
    for (int k = 0; k < 4; k++) { float x = v[sel >> (6 - 2 * k) & 3]; o[k] = neg ? -x : x; }
}
static int cond(const Vs *s, uint32_t w) { int x = s->cx == (int)(w >> 25 & 1), y = s->cy == (int)(w >> 24 & 1), op = w >> 22 & 3; return op == 0 ? x || y : op == 1 ? x && y : op == 2 ? x : y; }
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
                case 0x07: o[0] = most_of(a[0], 0); o[1] = most_of(a[1], 0); o[2] = a[2]; o[3] = least_of(most_of(a[3], -127.9961f), 127.9961f); s->cx = a[0] >= 0; s->cy = a[1] >= 0; break;
                case 0x08: for (int k = 0; k < 4; k++) o[k] = mul(a[k], b[k]); break;
                case 0x09: case 0x1a: for (int k = 0; k < 4; k++) o[k] = a[k] >= b[k]; break;
                case 0x0a: case 0x1b: for (int k = 0; k < 4; k++) o[k] = a[k] < b[k]; break;
                case 0x0b: for (int k = 0; k < 4; k++) o[k] = down(a[k]); break;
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
// Only a corner's place and its first texture coordinates are asked for, and most of a program is about light and colours. So a
// program is gone through once: what it does, in a row, without the jumps (those hang on switches, which are part of the key),
// and of that only what the two hang on. An `if` that hangs on the vertex stays one. What cannot be laid out so goes the long way (run), as does a corner where
// something came to no number: there 0 times anything is 0, which is not looked at here.
enum { ROW = 640, PLANS = 96, ONE = -1 };
typedef struct { uint8_t op, mask, to, cmp; int16_t from[3]; uint8_t rel[3], sw[3][4]; float sign[3]; B16 turn[3]; I4 flip[3], part; } Do;       // the last ones say the same as sw, sign and mask, for four numbers at once
typedef struct { uint32_t key[17], seen[3]; int ok, n, nout, nclear; uint16_t in; uint8_t clear[32], out[28][3] /* the place, the register, its part */; Do *row; } Plan;
static Plan plans[PLANS]; static Plan *plan; static unsigned nplans; static Do building[ROW]; static int nrow, al_now;
static void put_from(Do *d, int q, uint32_t i, uint32_t sel, int neg, int rel) {
    d->rel[q] = 0; d->from[q] = i < 32 ? i : 32 + (int)i - 32; if (i >= 32) { if (rel == 3) { int c = (int)i - 32 + al_now; d->from[q] = c >= 0 && c < 96 ? 32 + c : ONE; } else d->rel[q] = rel; }
    for (int k = 0; k < 4; k++) d->sw[q][k] = sel >> (6 - 2 * k) & 3; d->sign[q] = neg ? -1 : 1;
}
enum { IF = 0x28, ELSE, END, SKIP };     // from[0] of IF and SKIP: how many to leave out
static int mark(int op, uint32_t w) { if (nrow == ROW) return 3; Do *o = &building[nrow++]; memset(o, 0, sizeof *o); o->op = op; o->mask = w >> 22 & 3; o->cmp = w >> 24 & 3; return 0; }
static int ours;        // the innermost block is one made here: a jump out of it is not the end of it, as it is with the program's own
static int lay(uint32_t pc, uint32_t end, int depth);
static int block(uint32_t pc, uint32_t end, int depth) { int was = ours; ours = 0; int r = lay(pc, end, depth); ours = was; return r; }
static int range(uint32_t pc, uint32_t end, int depth) { int was = ours; ours = 1; int r = lay(pc, end, depth); ours = was; return r; }
static int lay(uint32_t pc, uint32_t end, int depth) {      // as run, below; 3: not possible
    if (depth > 8) return 1;
    while (pc < end && pc < 4096) {
        uint32_t w = pica.prog[pc], op = w >> 26, d;
        if (op < 0x20 || op >= 0x2e) {
            if (nrow == ROW) return 3; Do *o = &building[nrow]; memset(o, 0, sizeof *o); o->from[0] = o->from[1] = o->from[2] = ONE;
            if (op >= 0x30) {
                int i = op < 0x38, rel = w >> 22 & 3; d = pica.swz[w & 31]; o->op = 0x30; o->to = w >> 24 & 31;
                put_from(o, 0, w >> 17 & 31, d >> 5 & 255, d >> 4 & 1, 0); put_from(o, 1, i ? w >> 12 & 31 : w >> 10 & 127, d >> 14 & 255, d >> 13 & 1, i ? 0 : rel); put_from(o, 2, i ? w >> 5 & 127 : w >> 5 & 31, d >> 23 & 255, d >> 22 & 1, i ? rel : 0);
            } else {
                int i = op >= 0x18 && op <= 0x1b, rel = w >> 19 & 3; d = pica.swz[w & 127]; o->to = w >> 21 & 31;
                static const uint8_t same[0x20] = { [0] = 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, [0x12] = 0x13, 0x14, [0x18] = 4, 5, 10, 11 }; if (op < 0x2e && !same[op]) { pc++; continue; } o->op = op >= 0x2e ? 0x2e : same[op] - 1;
                put_from(o, 0, i ? w >> 14 & 31 : w >> 12 & 127, d >> 5 & 255, d >> 4 & 1, i ? 0 : rel); put_from(o, 1, i ? w >> 7 & 127 : w >> 7 & 31, d >> 14 & 255, d >> 13 & 1, i ? rel : 0);
            }
            if (o->op == 0x2e) o->cmp = (w >> 24 & 7) | (w >> 21 & 7) << 4; else for (int k = 0; k < 4; k++) o->mask |= (d >> (3 - k) & 1) << k;
            nrow++; pc++; continue;
        }
        uint32_t to = w >> 10 & 0xfff, n = w & 255; int bit = R[0x2B0] >> (w >> 22 & 15) & 1, r;
        switch (op) {
        case 0x22: return 1;
        case 0x20: return 2;
        case 0x23: return 3;
        case 0x2c: {        // over a few: those are its `else`. Where they end with a jump further on, what that goes over is what is done instead
            int al = al_now, after; if (to <= pc || to > end) return 3; uint32_t last = to, on = to, z = pica.prog[to - 1];
            if (to - 1 > pc && z >> 26 == 0x2d && (R[0x2B0] >> (z >> 22 & 15) & 1) == !(z & 1)) { on = z >> 10 & 0xfff; if (on <= to || on > end) return 3; last = to - 1; }
            if (mark(IF, w) || range(to, on, depth + 1)) return 3; after = al_now; al_now = al; if (mark(ELSE, 0) || range(pc + 1, last, depth + 1) || al_now != after || mark(END, 0)) return 3; pc = on; break;
        }
        case 0x25: case 0x28: {
            int al = al_now, after; if (mark(IF, w) || (op == 0x25 ? block(to, to + n, depth + 1) : block(pc + 1, to, depth + 1))) return 3;
            after = al_now; al_now = al; if (mark(ELSE, 0) || (op == 0x28 && block(to, to + n, depth + 1)) || al_now != after || mark(END, 0)) return 3; pc = op == 0x25 ? pc + 1 : to + n; break;
        }
        case 0x24: case 0x26: if (op == 0x24 || bit) { r = block(to, to + n, depth + 1); if (r == 1 || r == 3) return r; } pc++; break;
        case 0x27: r = bit ? block(pc + 1, to, depth + 1) : block(to, to + n, depth + 1); if (r) return r; pc = to + n; break;
        case 0x29: { uint32_t u = R[0x2B1 + (w >> 22 & 3)]; al_now = u >> 8 & 255; for (int i = 0; i <= (int)(u & 255); i++) { r = block(pc + 1, to + 1, depth + 1); if (r == 1 || r == 3) return r; if (r == 2) break; al_now += (int8_t)(u >> 16); } pc = to + 1; break; }
        case 0x2d: if (bit == !(n & 1)) { if (to <= pc || (to > end && ours)) return 3; pc = to; } else pc++; break;
        default: pc++;
        }
    }
    return 0;
}
static void lay_out(Plan *p) {
    nrow = al_now = ours = 0; p->ok = lay(R[0x2BA] & 0xffff, 4096, 0) != 3; p->n = p->nout = p->nclear = p->in = 0; memset(p->seen, 0, sizeof p->seen); if (!p->ok) return;
    uint8_t live[48] = { 0 } /* 0 in, 16 temporary, 32 out */; int ax = 0, ay = 0, cx = 0, cy = 0, n = R[0x4F] & 7; struct { uint8_t live[48]; int ax, ay, cx, cy, at; } ifs[10]; int deep = 0;
    for (int i = 0, o = 0; i < 16 && o < n; i++) if (R[0x2BD] >> i & 1) { for (int c = 0; c < 4; c++) { int m = R[0x50 + o] >> 8 * c & 31; if (m < 4 || m == 12 || m == 13) { uint8_t *q = p->out[p->nout++]; q[0] = m; q[1] = 32 + i; q[2] = c; live[32 + i] |= 1 << c; } } o++; }
    int at = nrow; for (int i = nrow; i--;) {               // backwards: what is still wanted
        Do d = building[i]; int need[3] = { 0 };
        if (d.op == END || d.op == ELSE) {      // the two ways end with the same wants; what either wants at its start is wanted before
            if (d.op == END) { if (deep == 10) { p->ok = 0; return; } deep++; } int k = deep - 1, was = ifs[k].at; uint8_t t[48]; int a = ax, b = ay, c = cx, e = cy; memcpy(t, live, 48);
            if (d.op == ELSE) { memcpy(live, ifs[k].live, 48); ax = ifs[k].ax; ay = ifs[k].ay; cx = ifs[k].cx; cy = ifs[k].cy; }
            memcpy(ifs[k].live, t, 48); ifs[k].ax = a; ifs[k].ay = b; ifs[k].cx = c; ifs[k].cy = e; if (d.op == END) { ifs[k].at = at; continue; }
            if (at != was) { memset(&d, 0, sizeof d); d.op = SKIP; d.from[0] = was - at; d.from[1] = d.from[2] = ONE; ifs[k].at = at; building[--at] = d; } continue;
        }
        if (d.op == IF) {
            int k = --deep; if (at == ifs[k].at) continue; for (int j = 0; j < 48; j++) live[j] |= ifs[k].live[j]; ax |= ifs[k].ax; ay |= ifs[k].ay; cx |= ifs[k].cx; cy |= ifs[k].cy;
            if (d.mask != 3) cx = 1; if (d.mask != 2) cy = 1; d.from[0] = ifs[k].at - at; building[--at] = d; continue;
        }
        if (d.op == 0x2e) { if (!cx && !cy) continue; need[0] = need[1] = (cx ? 1 : 0) | (cy ? 2 : 0); cx = cy = 0; }
        else if (d.op == 7 && (cx || cy)) { p->ok = 0; return; }        // not seen: it sets them too
        else if (d.op == 0x12) { int m = (d.mask & 1 && ax) | (d.mask & 2 && ay) << 1; if (!m) continue; d.mask = m; if (m & 1) ax = 0; if (m & 2) ay = 0; need[0] = m; }
        else {
            uint8_t *l = &live[d.to < 16 ? 32 + d.to : d.to]; int m = d.mask & *l; if (!m) continue; *l &= ~m; d.mask = m; d.to = l - live;
            switch (d.op) {
            case 1: need[0] = need[1] = 7; break; case 2: need[0] = need[1] = 15; break; case 3: need[0] = 7; need[1] = 15; break;
            case 4: need[0] = m & 6; need[1] = m & 10; break;
            case 5: case 6: case 0x0e: case 0x0f: need[0] = 1; break;
            case 7: case 0x0b: case 0x13: need[0] = m; break;
            case 0x30: need[2] = m; // and the two
            default: need[0] = need[1] = m;
            }
        }
        for (int q = 0; q < 3; q++) { if (!need[q] || d.from[q] < 0) continue; if (d.from[q] >= 32) { if (d.rel[q] == 1) ax = 1; else if (d.rel[q] == 2) ay = 1; else p->seen[(d.from[q] - 32) >> 5] |= 1u << (d.from[q] & 31); continue; } for (int k = 0; k < 4; k++) if (need[q] >> k & 1) live[d.from[q]] |= 1 << d.sw[q][k]; }
        building[--at] = d;
    }
    for (int i = 0; i < 48; i++) if (live[i]) { if (i < 16) p->in |= 1u << i; else p->clear[p->nclear++] = i; }
    p->n = nrow - at; free(p->row); p->row = memalign(16, (p->n + 1) * sizeof(Do)); if (!p->row) { p->ok = 0; return; } memcpy(p->row, building + at, p->n * sizeof(Do));
    for (int i = 0; i < p->n; i++) {
        Do *d = &p->row[i]; uint8_t t[16] __attribute__((aligned(16))); int32_t f[4] __attribute__((aligned(16)));
        for (int q = 0; q < 3; q++) { for (int k = 0; k < 16; k++) t[k] = d->sw[q][k >> 2] * 4 + (k & 3); d->turn[q] = *(B16 *)t; for (int k = 0; k < 4; k++) f[k] = d->sign[q] < 0 ? (int32_t)0x80000000u : 0; d->flip[q] = *(I4 *)f; }
        for (int k = 0; k < 4; k++) f[k] = -(d->mask >> k & 1); d->part = *(I4 *)f;
    }
}
void shade_program(void) {
    uint32_t k[17] = { pica_program(), R[0x2BA] & 0xffff, R[0x2B0] & 0xffff, R[0x2B1], R[0x2B2], R[0x2B3], R[0x2B4], R[0x2BD] & 0xffff, R[0x4F] & 7 }; memcpy(k + 9, &R[0x50], 28);
    if (plan && !memcmp(plan->key, k, sizeof k)) return;
    for (int i = 0; i < PLANS; i++) if (!memcmp(plans[i].key, k, sizeof k)) { plan = &plans[i]; return; }
    plan = &plans[nplans++ % PLANS]; memcpy(plan->key, k, sizeof k); lay_out(plan);
}
static int plan_ok(void) { return plan->ok; } static uint32_t plan_in(void) { return plan->in; }
// A register's four numbers are worked out together. One by one each of them waited for the one just put in memory
static int quick(V4 v[48], float pos[4], float uv[2]) {       // 0: the long way instead
    const V4 none = ALL(0.f), one = ALL(1.f); const Plan *p = plan; int ax = 0, ay = 0, cx = 0, cy = 0; I4 odd = { 0 };
    for (int i = 0; i < p->nclear; i++) v[p->clear[i]] = none; for (int i = 0; i < 3; i++) shade_seen[i] |= p->seen[i];
    for (const Do *d = p->row, *end = d + p->n; d < end; d++) {
        if (d->op == SKIP) { d += d->from[0]; continue; }
        if (d->op == IF) { int x = cx == d->cmp >> 1, y = cy == (d->cmp & 1); if (!(d->mask == 0 ? x || y : d->mask == 1 ? x && y : d->mask == 2 ? x : y)) d += d->from[0]; continue; }
        V4 f[3]; f[2] = none;
#define TAKE(q) do { int i = d->from[q]; V4 x; if (i < 32) x = i < 0 ? one : v[i]; else { i -= 32; if (d->rel[q]) i += d->rel[q] == 1 ? ax : ay; if (d->rel[q] && (i < 0 || i >= 96)) x = one; else { if (d->rel[q]) shade_seen[i >> 5] |= 1u << (i & 31); x = *(const V4 *)pica.cf[i]; } } f[q] = (V4)((I4)MIX(x, d->turn[q]) ^ d->flip[q]); } while (0)
        TAKE(0); TAKE(1); if (d->op == 0x30) TAKE(2);
#undef TAKE
        V4 a = f[0], b = f[1], o; float n[4] __attribute__((aligned(16))), w[4] __attribute__((aligned(16))), t;
        switch (d->op) {
        case 0x00: o = a + b; break;
        case 0x01: o = a * b; o = LANE(o, 0) + LANE(o, 1) + LANE(o, 2); odd |= (I4)(o - o); break;
        case 0x02: o = a * b; o = LANE(o, 0) + LANE(o, 1) + LANE(o, 2) + LANE(o, 3); odd |= (I4)(o - o); break;
        case 0x03: o = a * b; o = LANE(o, 0) + LANE(o, 1) + LANE(o, 2) + LANE(b, 3); odd |= (I4)(o - o); break;
        case 0x04: { const I4 l0 = { -1, 0, 0, 0 }, l1 = { 0, -1, 0, 0 }, l2 = { 0, 0, -1, 0 }, l3 = { 0, 0, 0, -1 }; V4 m = a * b; odd |= (I4)(m - m) & l1 & d->part; o = (V4)(((I4)one & l0) | ((I4)m & l1) | ((I4)a & l2) | ((I4)b & l3)); break; }
        case 0x05: *(V4 *)n = a; t = exp2f(n[0]); goto all;
        case 0x06: *(V4 *)n = a; t = log2f(n[0]); goto all;
        case 0x07: { const I4 l01 = { -1, -1, 0, 0 }, l2 = { 0, 0, -1, 0 }, l3 = { 0, 0, 0, -1 }; const V4 lo = ALL(-127.9961f), hi = ALL(127.9961f); V4 m = pick(lo > a, lo, a); m = pick(hi < m, hi, m); o = (V4)(((I4)pick(none > a, none, a) & l01) | ((I4)a & l2) | ((I4)m & l3)); break; }
        case 0x08: o = a * b; odd |= (I4)(o - o) & d->part; break;
        case 0x09: o = (V4)((a >= b) & (I4)one); break;
        case 0x0a: o = (V4)((a < b) & (I4)one); break;
        case 0x0b: o = FLOOR(a); break;
        case 0x0c: o = pick(a > b, a, b); break;
        case 0x0d: o = pick(a < b, a, b); break;
        case 0x0e: *(V4 *)n = a; t = 1 / n[0]; goto all;
        case 0x0f: *(V4 *)n = a; t = 1 / sqrtf(n[0]); goto all;
        case 0x12: { *(V4 *)n = a; float x = n[0], y = n[1]; if (d->mask & 1) { if (x - x != 0) return 0; ax = (int)x; } if (d->mask & 2) { if (y - y != 0) return 0; ay = (int)y; } continue; }
        case 0x2e: *(V4 *)n = a; *(V4 *)w = b; cx = compare(n[0], w[0], d->cmp & 7); cy = compare(n[1], w[1], d->cmp >> 4); continue;
        case 0x13: o = a; break;
        default: o = a * b; o = o + f[2]; odd |= (I4)(o - o) & d->part; break;
        all: if (t - t != 0) return 0; n[0] = n[1] = n[2] = n[3] = t; o = *(V4 *)n;
        }
        v[d->to] = pick(d->part, o, v[d->to]);
    }
    if (any(odd)) return 0;
    float r[14]; r[0] = r[1] = r[2] = r[12] = r[13] = 0; r[3] = 1; for (int i = 0; i < p->nout; i++) r[p->out[i][0]] = ((const float *)&v[p->out[i][1]])[p->out[i][2]];
    memcpy(pos, r, 16); uv[0] = r[12]; uv[1] = r[13]; return 1;
}
static inline uint32_t turn(uint32_t x, int n) { return x << n | x >> (32 - n); }
static void add(Mark *m, const uint32_t *w, uint32_t n) { uint32_t a = m->a, b = m->b; while (n--) { a = turn(a, 5) + *w++; b = turn(b ^ a, 11) + a * 5; } m->a = a; m->b = b; }
Mark shade_mark(Mark m, const uint32_t seen[3]) {
    add(&m, seen, 3); for (int w = 0; w < 3; w++) { int r = w * 32; for (uint32_t s = seen[w]; s; s >>= 1, r++) if (s & 1) add(&m, (const uint32_t *)pica.cf[r], 4); } return m;
}
Mark shade_shape(uint32_t first, uint32_t n, int sent, const uint32_t *ids, uint32_t count) {
    uint32_t id = pica_program(); Mark m = { id * 2654435761u + 1, id + 2 }; uint32_t w[4] = { sent ? count | 1u << 31 : count, R[0x2BA] & 0xffff, R[0x2BD], R[0x4F] & 7 }; add(&m, w, 4); add(&m, &R[0x2B0], 5); add(&m, &R[0x2BB], 2); add(&m, &R[0x50], 7);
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
    if (plain) {
        V4 r4[48]; float (*r)[4] = (float (*)[4])r4; uint64_t perm = R[0x2BB] | (uint64_t)R[0x2BC] << 32; for (int i = 0; i < 16; i++) if (plan->in >> i & 1) memcpy(r[i], start[i], 16);
        for (int i = 0; i < nfrom; i++) {
            const From *q = &from[i]; uint32_t p = q->va + index * q->stride; float *v = r[perm >> 4 * q->to & 15]; v[0] = v[1] = v[2] = 0; v[3] = 1;
            for (int k = 0; k < q->n; k++) v[k] = q->type == 0 ? (float)(int8_t)rd8(p + k) : q->type == 1 ? (float)rd8(p + k) : q->type == 2 ? (float)(int16_t)rd16(p + 2 * k) : rdf(p + 4 * k);
        }
        if (quick(r4, pos, uv)) return;
    }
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
    if (plan && plan->ok) {
        V4 r4[48]; float (*r)[4] = (float (*)[4])r4; memset(r, 0, 16 * 16); uint64_t to = R[0x2BB] | (uint64_t)R[0x2BC] << 32; int n = (R[0x242] & 15) + 1; if (n > 12) n = 12;
        for (int a = 0; a < n; a++) memcpy(r[to >> 4 * a & 15], pica_imm[i][a], 16); if (quick(r4, pos, uv)) return;
    }
    Vs s; memset(&s, 0, sizeof s); uint64_t perm = R[0x2BB] | (uint64_t)R[0x2BC] << 32; int m = (R[0x242] & 15) + 1; if (m > 12) m = 12;
    for (int a = 0; a < m; a++) memcpy(s.in[perm >> 4 * a & 15], pica_imm[i][a], 16);
    finish(&s, pos, uv);
}
