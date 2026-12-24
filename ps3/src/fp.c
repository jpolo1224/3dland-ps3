// Follows 3DNewLand's native/runtime/shaders/pica.frag and pica_sw.c (GPL-3.0-or-later), whose results it is checked with.
#include "fp.h"
#include "vp.h"
#include "pica.h"
#include <math.h>
#include <string.h>
enum { MOV = 1, MUL, ADD, MAD, DP3, DP4, MIN = 8, MAX, SLT, SGE, SLE, SGT, SNE, SEQ, FRC, FLR, KIL, TEX = 0x17, RCP = 0x1A, LG2 = 0x1D, RSQ = 0x1B };
enum { X = 1, Y = 2, Z = 4, W = 8, XYZ = 7, ALL = 15 };
enum { I_COL = 1, I_TC = 4 };
// registers. 0 is the result.
enum { R_PREV = 0, R_T0, R_T1, R_T2, R_BUF, R_NEXT, R_LP, R_LS, R_A, R_B, R_C, R_S0, R_S1, R_N, R_V, R_L, R_H, R_TAN, R_Q, R_X, R_Y, R_REFL, R_FD };
typedef struct { uint8_t type, idx, swz, neg, abs; int16_t id; float v[4]; } S;     // type 0 register, 1 input, 2 number
typedef struct { FpCode *o; const FpKey *k; int last; } F;
static uint32_t halves(uint32_t v) { return v << 16 | v >> 16; }
static S r_(int i) { S s = { 0, (uint8_t)i, 0xE4, 0, 0, -1, { 0 } }; return s; }
static S in_(int i) { S s = r_(i); s.type = 1; return s; }
static S k4(float a, float b, float c, float d) { S s = { 2, 0, 0xE4, 0, 0, -1, { a, b, c, d } }; return s; }
static S k1(float a) { return k4(a, a, a, a); }
static S num(int id) { S s = k1(0); s.id = id; return s; }
static S neg(S s) { s.neg ^= 1; return s; }
static S mag(S s) { s.abs = 1; s.neg = 0; return s; }
static S one(S s, int c) { s.swz = (s.swz >> 2 * c & 3) * 0x55; return s; }
static S pick(S s, int a, int b, int c, int d) { int n[4] = { a, b, c, d }, z = 0; for (int i = 0; i < 4; i++) z |= (s.swz >> 2 * n[i] & 3) << 2 * i; s.swz = z; return s; }
static int same_number(S a, S b) { return a.id == b.id && (a.id >= 0 || !memcmp(a.v, b.v, 16)); }
static uint32_t bits(S s) { return s.type | (s.type ? 0 : (uint32_t)s.idx << 2) | (uint32_t)s.swz << 9 | (uint32_t)s.neg << 17; }
static void put(F *f, int op, int d, int m, S a, S b, S c, int n, int unit, int flags /* 1 saturate, 2 sets the condition, 4 where it is not 0; 8: scale << 4 */) {
    FpCode *o = f->o; S s[3] = { a, b, c }; int spare = R_S0;
    for (int t = 1; t < 3; t++) for (int i = 0, first = -1; i < n; i++) {
        if (s[i].type != t) continue;
        if (first < 0) { first = i; continue; }
        if (t == 1 ? s[i].idx == s[first].idx : same_number(s[i], s[first])) continue;
        S from = s[i]; from.neg = from.abs = 0; put(f, MOV, spare, ALL, from, r_(0), r_(0), 1, 0, 0);
        s[i].type = 0; s[i].idx = spare++;
    }
    for (int i = n; i < 3; i++) s[i] = r_(0);
    if (o->n + 8 > FP_WORDS || o->patches >= 1023) { o->why = "too long"; return; }
    uint32_t input = 0; S *num = 0;
    for (int i = 0; i < n; i++) { if (s[i].type == 1) input = s[i].idx; if (s[i].type == 2) num = &s[i]; if (!s[i].type && s[i].idx >= o->regs) o->regs = s[i].idx + 1; }
    if (d >= o->regs) o->regs = d + 1;
    uint32_t w[8] = { (uint32_t)(d < 0 ? 0 : d) << 1 | (uint32_t)(flags >> 1 & 1) << 8 | (uint32_t)m << 9 | input << 13 | (uint32_t)unit << 17 | (uint32_t)op << 24 | (uint32_t)(d < 0) << 30 | (uint32_t)(flags & 1) << 31,
        bits(s[0]) | (flags & 4 ? 5u : 7u) << 18 | (flags & 4 ? 0u : 0xE4u) << 21 | (uint32_t)s[0].abs << 29, bits(s[1]) | (uint32_t)s[1].abs << 18 | (uint32_t)(flags >> 4 & 7) << 28, bits(s[2]) | (uint32_t)s[2].abs << 18 };
    f->last = o->n;
    if (num) { if (num->id >= 0) { o->patch[o->patches].word = o->n + 4; o->patch[o->patches++].id = num->id; } else memcpy(&w[4], num->v, 16); }
    for (int i = 0; i < (num ? 8 : 4); i++) o->w[o->n++] = halves(w[i]);
}
static void o1(F *f, int op, int d, int m, S a, int fl) { put(f, op, d, m, a, a, a, 1, 0, fl); }
static void o2(F *f, int op, int d, int m, S a, S b, int fl) { put(f, op, d, m, a, b, b, 2, 0, fl); }
static void mad(F *f, int d, int m, S a, S b, S c, int fl) { put(f, MAD, d, m, a, b, c, 3, 0, fl); }
static void tex(F *f, int d, int unit, S uv) { put(f, TEX, d, ALL, uv, uv, uv, 1, unit, 0); }
static void unit_length(F *f, int d, S a) {     // d.xyz = a / |a|, d.w = |a| squared
    o2(f, DP3, d, W, a, a, 0); o2(f, MAX, d, W, one(r_(d), 3), k1(1e-20f), 0);
    S l = one(r_(d), 3); l.abs = 1; o1(f, RSQ, R_X, X, l, 0); o2(f, MUL, d, XYZ, a, one(r_(R_X), 0), 0);
}
static void cross(F *f, int d, S a, S b) { o2(f, MUL, d, XYZ, pick(a, 1, 2, 0, 3), pick(b, 2, 0, 1, 3), 0); mad(f, d, XYZ, neg(pick(a, 2, 0, 1, 3)), pick(b, 1, 2, 0, 3), r_(d), 0); }
static void turn(F *f, int d, S v) {            // v turned by the quaternion in R_Q
    cross(f, R_X, r_(R_Q), v); mad(f, R_X, XYZ, v, one(r_(R_Q), 3), r_(R_X), 0); cross(f, R_Y, r_(R_Q), r_(R_X)); mad(f, d, XYZ, r_(R_Y), k1(2), v, 0);
}
// a table's value at entry R_X.x (whole) and the part R_X.z of the way to the next, into d.x
static void table(F *f, int d, int mask, int row, float scale) {
    mad(f, R_X, X | Y, pick(r_(R_X), 0, 0, 0, 0), k4(1 / 256.f, 0, 0, 0), k4(.5f / 256, (row + .5f) / 32, 0, 0), 0); tex(f, R_Y, 3, r_(R_X));
    o2(f, MUL, R_Y, ALL, r_(R_Y), k4(255 / 65535.f, 65280 / 65535.f, 255 / 65535.f, 65280 / 65535.f), 0); o2(f, ADD, R_Y, X, one(r_(R_Y), 0), one(r_(R_Y), 3), 0);
    o2(f, ADD, R_Y, Y, one(r_(R_Y), 1), one(r_(R_Y), 2), 0); o2(f, ADD, R_Y, Y, one(r_(R_Y), 1), k1(-32768 / 65535.f), 0); mad(f, d, mask, one(r_(R_Y), 1), one(r_(R_X), 2), one(r_(R_Y), 0), 0);
    // both numbers are kept at half their size, so that a step of nearly 1 fits
    o2(f, MUL, d, mask, r_(d), k1(2 * scale), 0);
}
static void light_table(F *f, int d, int mask, int nib, int row, int id, int two) {
    const FpKey *k = f->k; int sel = k->in >> 4 * nib & 7, ab = !(k->abs >> (1 + 4 * nib) & 1); static const float sc[8] = { 1, 2, 4, 8, 0, 0, .25f, .5f };
    switch (sel) {
    case 0: unit_length(f, R_Y, r_(R_H)); o2(f, DP3, R_X, X, r_(R_N), r_(R_Y), 0); break;
    case 1: unit_length(f, R_Y, r_(R_H)); o2(f, DP3, R_X, X, r_(R_V), r_(R_Y), 0); break;
    case 2: o2(f, DP3, R_X, X, r_(R_N), r_(R_V), 0); break;
    case 3: o2(f, DP3, R_X, X, r_(R_L), r_(R_N), 0); break;
    case 4: o2(f, DP3, R_X, X, r_(R_L), num(FPN_LIGHT + id * 7 + 5), 0); break;
    case 5: o2(f, DP3, R_Y, X, r_(R_N), r_(R_H), 0); mad(f, R_Y, XYZ, neg(r_(R_N)), one(r_(R_Y), 0), r_(R_H), 0); unit_length(f, R_Y, r_(R_Y)); o2(f, DP3, R_X, X, r_(R_Y), r_(R_TAN), 0); break;
    default: o1(f, MOV, R_X, X, k1(0), 0);
    }
    if (ab) {
        if (two) o1(f, MOV, R_X, X, mag(one(r_(R_X), 0)), 0); else o2(f, MAX, R_X, X, one(r_(R_X), 0), k1(0), 0);
        o2(f, MUL, R_X, Y, one(r_(R_X), 0), k1(256), 0); o1(f, FLR, R_X, X, one(r_(R_X), 1), 0); o2(f, MIN, R_X, X, one(r_(R_X), 0), k1(255), 0);
        o2(f, ADD, R_X, Z, one(r_(R_X), 1), neg(one(r_(R_X), 0)), 0);
    } else {
        o2(f, MUL, R_X, Y, one(r_(R_X), 0), k1(128), 0); o1(f, FLR, R_X, X, one(r_(R_X), 1), 0); o2(f, MAX, R_X, X, one(r_(R_X), 0), k1(-128), 0); o2(f, MIN, R_X, X, one(r_(R_X), 0), k1(127), 0);
        o2(f, ADD, R_X, Z, one(r_(R_X), 1), neg(one(r_(R_X), 0)), 0);
        o2(f, SLT, R_X, Y, one(r_(R_X), 0), k1(0), 0); mad(f, R_X, X, one(r_(R_X), 1), k1(256), one(r_(R_X), 0), 0);
    }
    table(f, d, mask, row, sc[k->lscale >> 4 * nib & 7]);
}
static int has(uint32_t cfg, int s) { static const uint8_t ok[9] = { 0x41, 0x48, 0x43, 0x0b, 0x73, 0x79, 0x4b, 0x4b, 0x7b }; return cfg < 9 && ok[cfg] >> s & 1; }
static void lighting(F *f) {
    const FpKey *k = f->k; uint32_t c0 = k->c0, c1 = k->c1, cfg = c0 >> 4 & 15, bump = c0 >> 28 & 3, bs = c0 >> 22 & 3;
    static const uint8_t off[7] = { 16, 17, 18, 19, 22, 21, 20 };
    f->o->vary |= VPO_QUAT | VPO_VIEW;
    o1(f, MOV, R_Q, ALL, in_(I_TC + 2), 0); o2(f, DP4, R_X, X, r_(R_Q), r_(R_Q), 0); o2(f, MAX, R_X, X, one(r_(R_X), 0), k1(1e-20f), 0); o1(f, RSQ, R_X, X, mag(one(r_(R_X), 0)), 0); o2(f, MUL, R_Q, ALL, r_(R_Q), one(r_(R_X), 0), 0);
    S n = k4(0, 0, 1, 0), t = k4(1, 0, 0, 0);
    if (bump && bs < 3) {
        mad(f, R_A, XYZ, r_(R_T0 + bs), k1(2), k1(-1), 0);
        if (bump == 1) {
            if (!(c0 >> 30 & 1)) { o2(f, MUL, R_B, X | Y, r_(R_A), r_(R_A), 0); o2(f, ADD, R_B, X, one(r_(R_B), 0), one(r_(R_B), 1), 0); o2(f, ADD, R_B, X, k1(1), neg(one(r_(R_B), 0)), 0); o2(f, MAX, R_B, X, one(r_(R_B), 0), k1(1e-20f), 0); o1(f, RSQ, R_B, Y, mag(one(r_(R_B), 0)), 0); o2(f, MUL, R_A, Z, one(r_(R_B), 0), one(r_(R_B), 1), 0); }
            n = r_(R_A);
        } else t = r_(R_A);
    }
    if (n.type == 2) { o1(f, MOV, R_N, XYZ, n, 0); n = r_(R_N); } if (t.type == 2) { o1(f, MOV, R_TAN, XYZ, t, 0); t = r_(R_TAN); }
    int tangent = 0; for (int s = 0; s < 7; s++) if ((k->in >> 4 * s & 7) == 5) tangent = 1;
    if (tangent) { o1(f, MOV, R_C, XYZ, n, 0); turn(f, R_TAN, t); n = r_(R_C); }
    turn(f, R_N, n);
    o1(f, MOV, R_C, XYZ, in_(I_TC + 3), 0); unit_length(f, R_V, r_(R_C));
    o1(f, MOV, R_LP, ALL, k4(0, 0, 0, 1), 0); o1(f, MOV, R_LS, ALL, k4(0, 0, 0, 1), 0);
    for (uint32_t li = 0; li <= k->n; li++) {
        int id = k->ids >> 4 * li & 7, b = FPN_LIGHT + id * 7; uint32_t lc = k->cfg >> 4 * id & 15; int two = lc >> 1 & 1;
#define HAVE(s) (!(c1 >> off[s] & 1) && has(cfg, s))
        // R_A.w how much of the light arrives; R_B the first highlight, R_REFL the second; R_L.w its angle
        o1(f, MOV, R_A, W, k1(1), 0);
        if (!(c1 >> (24 + id) & 1)) {
            o2(f, ADD, R_X, XYZ, r_(R_C), num(b + 4), 0); o2(f, DP3, R_X, X, r_(R_X), r_(R_X), 0); o2(f, MAX, R_X, X, one(r_(R_X), 0), k1(1e-20f), 0); o1(f, RSQ, R_X, Y, mag(one(r_(R_X), 0)), 0); o2(f, MUL, R_X, X, one(r_(R_X), 0), one(r_(R_X), 1), 0);
            mad(f, R_X, X, one(r_(R_X), 0), one(num(b + 6), 1), one(num(b + 6), 0), 1);
            o2(f, MUL, R_X, Y, one(r_(R_X), 0), k1(256), 0); o1(f, FLR, R_X, X, one(r_(R_X), 1), 0); o2(f, MIN, R_X, X, one(r_(R_X), 0), k1(255), 0); o2(f, ADD, R_X, Z, one(r_(R_X), 1), neg(one(r_(R_X), 0)), 0);
            table(f, R_A, W, 16 + id, 1);
        }
        if (lc & 1) unit_length(f, R_L, num(b + 4)); else { o2(f, ADD, R_L, XYZ, r_(R_C), num(b + 4), 0); unit_length(f, R_L, r_(R_L)); }
        o2(f, ADD, R_H, XYZ, r_(R_V), r_(R_L), 0);
        if (!(c1 >> (8 + id) & 1)) { light_table(f, R_FD, X, 2, 8 + id, id, two); o2(f, MUL, R_A, W, one(r_(R_A), 3), one(r_(R_FD), 0), 0); }
        o1(f, MOV, R_B, XYZ, num(b), 0); if (HAVE(0)) { light_table(f, R_FD, X, 0, 0, id, two); o2(f, MUL, R_B, XYZ, r_(R_B), one(r_(R_FD), 0), 0); }
        if (HAVE(6)) light_table(f, R_REFL, XYZ, 6, 6, id, two); else o1(f, MOV, R_REFL, XYZ, k1(1), 0);
        if (HAVE(5)) light_table(f, R_REFL, Y, 5, 5, id, two);
        if (HAVE(4)) light_table(f, R_REFL, Z, 4, 4, id, two);
        o2(f, MUL, R_REFL, XYZ, r_(R_REFL), num(b + 1), 0);
        if (HAVE(1)) { light_table(f, R_FD, X, 1, 1, id, two); o2(f, MUL, R_REFL, XYZ, r_(R_REFL), one(r_(R_FD), 0), 0); }
        if (HAVE(3) && (c0 & 12)) { light_table(f, R_FD, X, 3, 3, id, two); if (c0 & 4) o1(f, MOV, R_LP, W, one(r_(R_FD), 0), 0); if (c0 & 8) o1(f, MOV, R_LS, W, one(r_(R_FD), 0), 0); }
        o2(f, DP3, R_L, W, r_(R_L), r_(R_N), 0); if (two) o1(f, MOV, R_L, W, mag(one(r_(R_L), 3)), 0); else o2(f, MAX, R_L, W, one(r_(R_L), 3), k1(0), 0);
        if (lc & 12) {
            o2(f, DP3, R_X, X, r_(R_H), r_(R_H), 0); o2(f, MAX, R_X, X, one(r_(R_X), 0), k1(1e-20f), 0); o1(f, RCP, R_X, X, one(r_(R_X), 0), 0); o2(f, MUL, R_X, X, one(r_(R_L), 3), one(r_(R_X), 0), 1);
            if (lc & 4) o2(f, MUL, R_B, XYZ, r_(R_B), one(r_(R_X), 0), 0);
            if (lc & 8) o2(f, MUL, R_REFL, XYZ, r_(R_REFL), one(r_(R_X), 0), 0);
        }
        o2(f, ADD, R_B, XYZ, r_(R_B), r_(R_REFL), 0);
        if (c0 >> 27 & 1) { o2(f, SGT, R_X, X, one(r_(R_L), 3), k1(0), 0); o2(f, MUL, R_B, XYZ, r_(R_B), one(r_(R_X), 0), 0); }
        mad(f, R_LS, XYZ, r_(R_B), one(r_(R_A), 3), r_(R_LS), 0);
        o2(f, MUL, R_X, XYZ, num(b + 2), one(r_(R_L), 3), 0); o2(f, ADD, R_X, XYZ, r_(R_X), num(b + 3), 0); mad(f, R_LP, XYZ, r_(R_X), one(r_(R_A), 3), r_(R_LP), 0);
    }
    o2(f, ADD, R_LP, XYZ, r_(R_LP), num(FPN_AMBIENT), 0); o1(f, MOV, R_LP, ALL, r_(R_LP), 1); o1(f, MOV, R_LS, ALL, r_(R_LS), 1);
}
static S source(F *f, int stage, uint32_t s) {
    switch (s) {
    case 0: f->o->vary |= VPO_COL; return in_(I_COL);
    case 1: return f->k->light ? r_(R_LP) : k1(0); case 2: return f->k->light ? r_(R_LS) : k1(0);
    case 3: case 4: case 5: return f->k->tex >> (s - 3) & 1 ? r_(R_T0 + s - 3) : k4(0, 0, 0, 1);
    case 13: return stage ? r_(R_BUF) : k1(0); case 14: return num(FPN_KONST + stage); case 15: return stage ? r_(R_PREV) : k1(0);
    }
    return k1(0);
}
// one operand: as it is, or taken from 1 (then through a register)
static S operand(F *f, S s, uint32_t op, int alpha, int d, int mask) {
    int inv = op & 1;
    if (alpha) { static const uint8_t c[4] = { 3, 0, 1, 2 }; s = one(s, c[op >> 1 & 3]); }
    else switch (op & 14) { case 2: s = one(s, 3); break; case 4: s = one(s, 0); break; case 8: s = one(s, 1); break; case 12: s = one(s, 2); break; }
    if (!alpha && op > 5 && op != 8 && op != 9 && op != 12 && op != 13) inv = 0;
    if (!inv) return s;
    o2(f, ADD, d, mask, k1(1), neg(s), 0); return r_(d);
}
static void combine(F *f, int d, int m, uint32_t op, const S *s, int scale) {
    int fl = 1 | (scale == 3 ? 0 : scale) << 4; S a = s[0], b = s[1], c = s[2];
    if (scale == 3) fl = 1;
    switch (op) {
    case 1: o2(f, MUL, d, m, a, b, fl); return; case 2: o2(f, ADD, d, m, a, b, fl); return; case 5: o2(f, ADD, d, m, a, neg(b), fl); return;
    case 3: o2(f, ADD, R_X, m, a, b, 0); o2(f, ADD, d, m, r_(R_X), k1(-.5f), fl); return;
    case 4: o2(f, ADD, R_X, m, k1(1), neg(c), 0); o2(f, MUL, R_X, m, b, r_(R_X), 0); mad(f, d, m, a, c, r_(R_X), fl); return;
    case 6: case 7: o2(f, ADD, R_X, XYZ, a, k1(-.5f), 0); o2(f, ADD, R_Y, XYZ, b, k1(-.5f), 0); o2(f, DP3, R_X, ALL, r_(R_X), r_(R_Y), 0); o2(f, MUL, d, m, r_(R_X), k1(4), fl); return;
    case 8: mad(f, d, m, a, b, c, fl); return; case 9: o2(f, ADD, R_X, m, a, b, 0); o2(f, MUL, d, m, r_(R_X), c, fl); return;
    }
    o1(f, MOV, d, m, a, fl);
}
int fp_build(FpCode *o, const FpKey *k) {
    memset(o, 0, sizeof *o); o->regs = 2; F f_ = { o, k, 0 }, *f = &f_;
    for (int u = 0; u < 3; u++) if (k->tex >> u & 1) {
        int second = u == 1 || (u == 2 && k->tex >> 13 & 1); S uv = u == 2 && !second ? in_(I_TC + 1) : in_(I_TC);
        o->vary |= u == 2 && !second ? VPO_UV2 : VPO_UV01; if (second) uv = pick(uv, 2, 3, 2, 3);
        tex(f, R_T0 + u, u, uv);
        // the border's colour where the 3DS has one: the RSX has its own, set with the texture
    }
    if (k->light) lighting(f);
    // stages at the end that only hand on what they were given are left out
    int last = 5; while (last > 0 && (k->src[last] & 0xf000f) == 0xf000f && !(k->op[last] & 0x700f) && !(k->comb[last] & 0xf000f) && !(k->scale[last] & 0x30003)) last--;
    int buffered = 0; for (int i = 1; i <= last; i++) for (int q = 0; q < 3; q++) if ((k->src[i] >> 4 * q & 15) == 13 || (k->src[i] >> (16 + 4 * q) & 15) == 13) buffered = i;
    if (buffered) o1(f, MOV, R_NEXT, ALL, num(FPN_BUF), 0);
    for (int i = 0; i <= last; i++) {
        uint32_t src = k->src[i], ops = k->op[i], cr = k->comb[i] & 15, ca = k->comb[i] >> 16 & 15; S c[3], a[3];
        for (int q = 0; q < 3; q++) {
            uint32_t sc = src >> 4 * q & 15, sa = src >> (16 + 4 * q) & 15; if (!i && sc == 15) sc = src >> 8 & 15; if (!i && sa == 15) sa = src >> 24 & 15;
            static const uint8_t uses[16] = { 1, 3, 3, 3, 7, 3, 3, 3, 7, 7, 1, 1, 1, 1, 1, 1 };
            if (uses[cr] >> q & 1) c[q] = operand(f, source(f, i, sc), ops >> 4 * q & 15, 0, R_A + q, XYZ);
            if (cr != 7 && uses[ca] >> q & 1) a[q] = operand(f, source(f, i, sa), ops >> (12 + 4 * q) & 7, 1, R_A + q, W);
        }
        // colour first into R_REFL: the alpha may still read the stage before
        combine(f, R_REFL, XYZ, cr, c, k->scale[i] & 3);
        if (cr == 7) { o2(f, MUL, R_REFL, W, one(r_(R_X), 0), k1(4), 1 | (k->scale[i] >> 16 & 3) << 4); } else combine(f, R_REFL, W, ca, a, k->scale[i] >> 16 & 3);
        if (buffered > i) {
            o1(f, MOV, R_BUF, ALL, r_(R_NEXT), 0);
            int m = i < 4 ? (k->buffer >> (8 + i) & 1 ? XYZ : 0) | (k->buffer >> (12 + i) & 1 ? W : 0) : 0; if (m) o1(f, MOV, R_NEXT, m, r_(R_REFL), 0);
        }
        o1(f, MOV, R_PREV, ALL, r_(R_REFL), 0);
    }
    if (k->alpha & 1 && (k->alpha >> 4 & 7) != 1) {
        int fn = k->alpha >> 4 & 7; static const uint8_t t[8] = { 0, 0, SNE, SEQ, SGE, SGT, SLE, SLT };    // where the pixel goes
        if (!fn) o1(f, MOV, R_X, X, k1(1), 2);
        else { mad(f, R_X, X, one(r_(R_PREV), 3), k1(255), k1(.5f), 0); o1(f, FLR, R_X, X, one(r_(R_X), 0), 0); o2(f, t[fn], R_X, X, one(r_(R_X), 0), num(FPN_ALPHA), 2); }
        put(f, KIL, -1, 0, r_(0), r_(0), r_(0), 0, 0, 4); o->kill = 1;
    }
    if ((k->buffer & 7) == 5) {     // fog, by the 3DS's own depth: coordinate 1's w is z, coordinate 3's is w
        o->vary |= VPO_UV2 | VPO_VIEW;
        o1(f, MOV, R_X, X, one(in_(I_TC + 1), 3), 0); o1(f, MOV, R_X, Y, one(in_(I_TC + 3), 3), 0);
        o1(f, RCP, R_X, Z, one(r_(R_X), 1), 0); o2(f, MUL, R_X, X, one(r_(R_X), 0), one(r_(R_X), 2), 0); mad(f, R_FD, X, one(r_(R_X), 0), one(num(FPN_DEPTH), 0), one(num(FPN_DEPTH), 1), k->wbuffer ? 0 : 1);
        if (k->wbuffer) o2(f, MUL, R_FD, X, one(r_(R_FD), 0), one(r_(R_X), 1), 1);
        if (k->buffer >> 16 & 1) o2(f, ADD, R_FD, X, k1(1), neg(one(r_(R_FD), 0)), 0);
        o2(f, MUL, R_X, Y, one(r_(R_FD), 0), k1(128), 0); o1(f, FLR, R_X, X, one(r_(R_X), 1), 0); o2(f, MIN, R_X, X, one(r_(R_X), 0), k1(127), 0); o2(f, ADD, R_X, Z, one(r_(R_X), 1), neg(one(r_(R_X), 0)), 0);
        table(f, R_FD, X, 24, 1); o1(f, MOV, R_FD, X, one(r_(R_FD), 0), 1);
        o2(f, ADD, R_X, XYZ, r_(R_PREV), neg(num(FPN_FOG)), 0); mad(f, R_PREV, XYZ, r_(R_X), one(r_(R_FD), 0), num(FPN_FOG), 0);
    }
    if (o->why) return 0;
    o1(f, MOV, R_PREV, ALL, r_(R_PREV), 0); o->w[f->last] |= halves(1); return !o->why;
}
void fp_key(FpKey *k, const uint32_t *r) {
    static const uint8_t at[6] = { 0xC0, 0xC8, 0xD0, 0xD8, 0xF0, 0xF8 }; memset(k, 0, sizeof *k);
    for (int i = 0; i < 6; i++) { k->src[i] = r[at[i]] & 0x0fff0fff; k->op[i] = r[at[i] + 1] & 0x777fff; k->comb[i] = r[at[i] + 2] & 0xf000f; k->scale[i] = r[at[i] + 4] & 0x30003; }
    k->buffer = r[0xE0] & 0x1ff07; if ((k->buffer & 7) != 5) k->buffer &= 0xff00; k->alpha = r[0x104] & 0x71; if (!(k->alpha & 1)) k->alpha = 0;
    k->tex = r[0x80] & 7; if (k->tex & 4) k->tex |= r[0x80] & 0x2000;
    k->wbuffer = !(r[0x6D] & 1) && (k->buffer & 7) == 5; k->light = r[0x8F] & 1 && !(r[0x1C6] & 1); if (!k->light) return;
    k->c0 = r[0x1C3] & 0x78C000FC; k->c1 = r[0x1C4]; k->n = r[0x1C2] & 7; k->abs = r[0x1D0] & 0x2222222; k->in = r[0x1D1] & 0x7777777; k->lscale = r[0x1D2] & 0x7777777;
    for (uint32_t i = 0; i <= k->n; i++) { uint32_t id = r[0x1D9] >> 4 * i & 7; k->ids |= id << 4 * i; k->cfg |= (r[0x149 + 0x10 * id] & 15) << 4 * id; }
}
static float small(uint32_t v, int e, int m) {  // the 3DS's short floating-point numbers
    uint32_t man = v & ((1u << m) - 1), ex = v >> m & ((1u << e) - 1), s = v >> (m + e) & 1; if (!ex && !man) return s ? -0.f : 0.f;
    return ldexpf(1 + man / (float)(1u << m), (int)ex - (1 << (e - 1)) + 1) * (s ? -1 : 1);
}
static void bytes(float *o, uint32_t v) { for (int i = 0; i < 4; i++) o[i] = (v >> 8 * i & 255) / 255.f; }
static void tens(float *o, uint32_t v) { o[0] = (v >> 20 & 255) / 255.f; o[1] = (v >> 10 & 255) / 255.f; o[2] = (v & 255) / 255.f; o[3] = 0; }
void fp_numbers(float n[FPN_COUNT][4], const uint32_t *r) {
    static const uint8_t at[6] = { 0xC3, 0xCB, 0xD3, 0xDB, 0xF3, 0xFB }; for (int i = 0; i < 6; i++) bytes(n[i], r[at[i]]);
    bytes(n[FPN_BUF], r[0xFD]); bytes(n[FPN_FOG], r[0xE1]); for (int c = 0; c < 4; c++) n[FPN_ALPHA][c] = r[0x104] >> 8 & 255;
    n[FPN_DEPTH][0] = pica_f24(r[0x4D]); n[FPN_DEPTH][1] = pica_f24(r[0x4E]); tens(n[FPN_AMBIENT], r[0x1C0]);
    static const uint8_t bo[3] = { 0x81, 0x91, 0x99 }; for (int i = 0; i < 3; i++) bytes(n[FPN_BORDER + i], r[bo[i]]);
    // The lights are seldom changed between two draws, and making numbers of them is slow
    static uint32_t was[8][12]; static float (*whose)[4]; int all = whose != n; whose = n;
    for (int l = 0; l < 8; l++) {
        const uint32_t *b = r + 0x140 + 16 * l; float (*o)[4] = n + FPN_LIGHT + 7 * l; if (!all && !memcmp(was[l], b, sizeof was[l])) continue; memcpy(was[l], b, sizeof was[l]); for (int c = 0; c < 4; c++) tens(o[c], b[c]);
        o[4][0] = small(b[4] & 0xffff, 5, 10); o[4][1] = small(b[4] >> 16, 5, 10); o[4][2] = small(b[5] & 0xffff, 5, 10); o[4][3] = 0;
        for (int c = 0; c < 3; c++) { uint32_t v = (c == 2 ? b[7] : b[6] >> 16 * c) & 0x1fff; o[5][c] = ((int)(v ^ 0x1000) - 0x1000) / 2047.f; } o[5][3] = 0;
        o[6][0] = small(b[10] & 0xfffff, 7, 12); o[6][1] = small(b[11] & 0xfffff, 7, 12); o[6][2] = o[6][3] = 0;
    }
}
static uint32_t pair(float v, float d) { int a = (int)floorf(v * .5f * 65535 + .5f), b = (int)floorf(d * .5f * 65535 + .5f) + 32768; return (uint32_t)(a < 0 ? 0 : a > 65535 ? 65535 : a) << 16 | (uint32_t)(b < 0 ? 0 : b > 65535 ? 65535 : b); }
void fp_table(uint32_t *t, const uint32_t *light) { for (int i = 0; i < 256; i++) { uint32_t e = light[i]; int d = e >> 12 & 0x7ff; if (e >> 23 & 1) d = -d; t[i] = pair((e & 0xfff) / 4095.f, d / 2047.f); } }
void fp_fog(uint32_t *t, const uint32_t *fog) { for (int i = 0; i < 128; i++) { int d = fog[i] & 0x1fff; if (d >= 0x1000) d -= 0x2000; t[i] = pair((fog[i] >> 13 & 0x7ff) / 2047.f, d / 2047.f); } }
void fp_tables(uint32_t *t, const uint32_t light[24][256], const uint32_t fog[128]) { for (int l = 0; l < 24; l++) fp_table(t + l * 256, light[l]); fp_fog(t + 24 * 256, fog); }
void fp_copy(FpCode *o) { memset(o, 0, sizeof *o); o->regs = 2; FpKey k; memset(&k, 0, sizeof k); F f = { o, &k, 0 }; tex(&f, R_PREV, 0, in_(I_TC)); o->w[f.last] |= halves(1); }
void fp_show(FpCode *o) {
    memset(o, 0, sizeof *o); o->regs = 2; FpKey k; memset(&k, 0, sizeof k); F f = { o, &k, 0 }; tex(&f, R_T0, 0, in_(I_TC));
    for (int i = 0; i < 3; i++) o2(&f, DP3, R_T1, X << i, r_(R_T0), num(i), 0); mad(&f, R_T1, XYZ, one(r_(R_T0), 3), num(4), r_(R_T1), 0); o2(&f, ADD, R_PREV, XYZ, r_(R_T1), num(3), 1); o1(&f, MOV, R_PREV, W, r_(R_T0), 0); o->w[f.last] |= halves(1);
}
void fp_paint(FpCode *o) { memset(o, 0, sizeof *o); o->regs = 2; FpKey k; memset(&k, 0, sizeof k); F f = { o, &k, 0 }; tex(&f, R_T0, 0, in_(I_TC)); o2(&f, MUL, R_PREV, ALL, r_(R_T0), num(0), 0); o->w[f.last] |= halves(1); }
