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
enum { R_PREV = 0, R_T0, R_T1, R_T2, R_BUF, R_NEXT, R_LP, R_LS, R_A, R_B, R_C, R_S0, R_S1, R_N, R_V, R_L, R_H, R_TAN, R_Q, R_X, R_Y, R_REFL, R_FD, R_T };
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
static void unit_length(F *f, int d, S a, int some) {     // d.xyz = a / |a|; some: it is never 0 long
    o2(f, DP3, d, W, a, a, 0); if (!some) o2(f, MAX, d, W, one(r_(d), 3), k1(1e-20f), 0);
    S l = one(r_(d), 3); l.abs = 1; o1(f, RSQ, R_X, X, l, 0); o2(f, MUL, d, XYZ, a, one(r_(R_X), 0), 0);
}
static void cross(F *f, int d, S a, S b) { o2(f, MUL, d, XYZ, pick(a, 1, 2, 0, 3), pick(b, 2, 0, 1, 3), 0); mad(f, d, XYZ, neg(pick(a, 2, 0, 1, 3)), pick(b, 1, 2, 0, 3), r_(d), 0); }
static void turn(F *f, int d, S v) {            // v turned by the quaternion in R_Q
    cross(f, R_X, r_(R_Q), v); mad(f, R_X, XYZ, v, one(r_(R_Q), 3), r_(R_X), 0); cross(f, R_Y, r_(R_Q), r_(R_X)); mad(f, d, XYZ, r_(R_Y), k1(2), v, 0);
}
// The light and fog tables are one texture, TW wide, and the RSX goes between two entries by itself. A row begins with entry
// 0 for what goes from 0 to 1, and with entry -128 for what goes from -1 to 1; past its end it stays as it was there.
enum { TW = FP_TABLE_WIDTH };
static S table(F *f, S at, int both, float row) {
    S c = k4((both ? 128.f : 256.f) / TW, (both ? 128.5f : .5f) / TW, (row + .5f) / 32, 0); mad(f, R_Y, X | Y, at, pick(c, 0, 3, 3, 3), pick(c, 1, 2, 2, 2), 0); tex(f, R_Y, 3, r_(R_Y)); return one(r_(R_Y), both);
}
static void light_table(F *f, int d, int mask, int nib, int row, int id, S L, int two) {
    const FpKey *k = f->k; int sel = k->in >> 4 * nib & 7, ab = !(k->abs >> (1 + 4 * nib) & 1), fl = ab && !two; static const uint8_t sc[8] = { 0, 1, 2, 3, 0, 0, 6, 5 };
    switch (sel) {      // between -1 and 1; fl: what is below 0 becomes 0 at once
    case 0: case 1: o2(f, DP3, R_Y, X, r_(R_H), r_(R_H), 0); o2(f, MAX, R_Y, X, one(r_(R_Y), 0), k1(1e-20f), 0); o1(f, RSQ, R_Y, X, mag(one(r_(R_Y), 0)), 0); o2(f, DP3, R_X, X, r_(sel ? R_V : R_N), r_(R_H), 0); o2(f, MUL, R_X, X, one(r_(R_X), 0), one(r_(R_Y), 0), fl); break;
    case 2: o2(f, DP3, R_X, X, r_(R_N), r_(R_V), fl); break;
    case 3: o2(f, DP3, R_X, X, r_(R_N), L, fl); break;
    case 4: o2(f, DP3, R_X, X, L.type ? (o1(f, MOV, R_L, XYZ, L, 0), r_(R_L)) : L, num(FPN_LIGHT + id * FPN_EACH + 5), fl); break;
    case 5: o2(f, DP3, R_Y, X, r_(R_N), r_(R_H), 0); mad(f, R_Y, XYZ, neg(r_(R_N)), one(r_(R_Y), 0), r_(R_H), 0); unit_length(f, R_Y, r_(R_Y), 0); o2(f, DP3, R_X, X, r_(R_Y), r_(R_TAN), fl); break;
    default: o1(f, MOV, R_X, X, k1(0), 0);
    }
    if (two && ab) o1(f, MOV, R_X, X, mag(one(r_(R_X), 0)), 1);
    o1(f, MOV, d, mask, table(f, one(r_(R_X), 0), !ab, row), sc[k->lscale >> 4 * nib & 7] << 4);
}
static int has(uint32_t cfg, int s) { static const uint8_t ok[9] = { 0x41, 0x48, 0x43, 0x0b, 0x73, 0x79, 0x4b, 0x4b, 0x7b }; return cfg < 9 && ok[cfg] >> s & 1; }
static void lighting(F *f) {
    const FpKey *k = f->k; uint32_t c0 = k->c0, c1 = k->c1, cfg = c0 >> 4 & 15, bump = c0 >> 28 & 3, bs = c0 >> 22 & 3;
    static const uint8_t off[7] = { 16, 17, 18, 19, 22, 21, 20 };
    f->o->vary |= VPO_QUAT | VPO_VIEW;
    int tangent = 0; for (int s = 0; s < 7; s++) if ((k->in >> 4 * s & 7) == 5) tangent = 1;
    if (tangent || (bump == 1 && bs < 3)) {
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
        if (tangent) { o1(f, MOV, R_C, XYZ, n, 0); turn(f, R_TAN, t); n = r_(R_C); }
        turn(f, R_N, n);
    } else {            // where the quaternion turns (0, 0, 1), without making it one of length 1 first
        S q = in_(I_TC + 2); o2(f, MUL, R_N, XYZ, pick(q, 1, 0, 3, 3), k4(1, -1, 1, 0), 0); o2(f, MUL, R_N, XYZ, r_(R_N), one(q, 3), 0); mad(f, R_N, XYZ, q, one(q, 2), r_(R_N), 1 << 4);
        o2(f, DP4, R_X, X, q, q, 0); o1(f, RCP, R_X, X, one(r_(R_X), 0), 0); mad(f, R_N, XYZ, r_(R_N), one(r_(R_X), 0), k4(0, 0, -1, 0), 0);
    }
    o1(f, MOV, R_C, XYZ, in_(I_TC + 3), 0); unit_length(f, R_V, r_(R_C), 1);
    o1(f, MOV, R_LP, W, k1(1), 0); o1(f, MOV, R_LS, W, k1(1), 0);
    for (uint32_t li = 0; li <= k->n; li++) {
        int id = k->ids >> 4 * li & 7, b = FPN_LIGHT + id * FPN_EACH, last = li == k->n; uint32_t lc = k->cfg >> 4 * id & 15; int two = lc >> 1 & 1;
#define HAVE(s) (!(c1 >> off[s] & 1) && has(cfg, s))
        // R_A.w how much of the light arrives, if not all of it; R_B the highlights; R_L.w the light's angle
        int part = 0;
        if (!(c1 >> (24 + id) & 1)) {
            o2(f, ADD, R_X, XYZ, r_(R_C), num(b + 4), 0); o2(f, DP3, R_X, X, r_(R_X), r_(R_X), 0); o2(f, MAX, R_X, X, one(r_(R_X), 0), k1(1e-20f), 0); o1(f, RSQ, R_X, Y, mag(one(r_(R_X), 0)), 0); o2(f, MUL, R_X, X, one(r_(R_X), 0), one(r_(R_X), 1), 0);
S n = num(b + 6); mad(f, R_Y, X | Y, one(r_(R_X), 0), pick(n, 1, 3, 3, 3), pick(n, 0, 2, 2, 2), 0); tex(f, R_Y, 3, r_(R_Y)); o1(f, MOV, R_A, W, one(r_(R_Y), 0), 0); part = 1;
        }
        S L = num(b + 7);       // far away: its direction is the same everywhere
        if (!(lc & 1)) { o2(f, ADD, R_L, XYZ, r_(R_C), num(b + 4), 0); unit_length(f, R_L, r_(R_L), 0); L = r_(R_L); }
        o2(f, ADD, R_H, XYZ, r_(R_V), L, 0);
        if (!(c1 >> (8 + id) & 1)) { light_table(f, R_FD, X, 2, 8 + id, id, L, two); if (part) o2(f, MUL, R_A, W, one(r_(R_A), 3), one(r_(R_FD), 0), 0); else o1(f, MOV, R_A, W, one(r_(R_FD), 0), 0); part = 1; }
        if (HAVE(0)) { light_table(f, R_FD, X, 0, 0, id, L, two); o2(f, MUL, R_B, XYZ, num(b), one(r_(R_FD), 0), 0); } else o1(f, MOV, R_B, XYZ, num(b), 0);
        int turns = HAVE(4) || HAVE(5) || HAVE(6); S second = num(b + 1);
        if (turns) {
            if (HAVE(6)) light_table(f, R_REFL, XYZ, 6, 6, id, L, two); else o1(f, MOV, R_REFL, XYZ, k1(1), 0);
            if (HAVE(5)) light_table(f, R_REFL, Y, 5, 5, id, L, two);
            if (HAVE(4)) light_table(f, R_REFL, Z, 4, 4, id, L, two);
            o2(f, MUL, R_REFL, XYZ, r_(R_REFL), num(b + 1), 0); second = r_(R_REFL);
        }
        S by = k1(1); int have1 = HAVE(1); if (have1) { light_table(f, R_T, X, 1, 1, id, L, two); by = one(r_(R_T), 0); }
        if (HAVE(3) && (c0 & 12)) { light_table(f, R_FD, X, 3, 3, id, L, two); if (c0 & 4) o1(f, MOV, R_LP, W, one(r_(R_FD), 0), 0); if (c0 & 8) o1(f, MOV, R_LS, W, one(r_(R_FD), 0), 0); }
        o2(f, DP3, R_L, W, r_(R_N), L, two ? 0 : 1); if (two) o1(f, MOV, R_L, W, mag(one(r_(R_L), 3)), 0);
        if (lc & 12) {
            o2(f, DP3, R_X, X, r_(R_H), r_(R_H), 0); o2(f, MAX, R_X, X, one(r_(R_X), 0), k1(1e-20f), 0); o1(f, RCP, R_X, X, one(r_(R_X), 0), 0); o2(f, MUL, R_X, X, one(r_(R_L), 3), one(r_(R_X), 0), 1);
            if (lc & 4) o2(f, MUL, R_B, XYZ, r_(R_B), one(r_(R_X), 0), 0);
            if (lc & 8) { o2(f, MUL, R_REFL, XYZ, second, one(r_(R_X), 0), 0); second = r_(R_REFL); }
        }
        if (have1) mad(f, R_B, XYZ, second, by, r_(R_B), 0); else o2(f, ADD, R_B, XYZ, r_(R_B), second, 0);
        if (c0 >> 27 & 1) { o2(f, SGT, R_X, X, one(r_(R_L), 3), k1(0), 0); o2(f, MUL, R_B, XYZ, r_(R_B), one(r_(R_X), 0), 0); }
        // the sums over the lights, kept between 0 and 1 at the end
        S to = r_(R_B); if (part) { if (li) mad(f, R_LS, XYZ, to, one(r_(R_A), 3), r_(R_LS), last); else o2(f, MUL, R_LS, XYZ, to, one(r_(R_A), 3), last); }
        else if (li) o2(f, ADD, R_LS, XYZ, to, r_(R_LS), last); else o1(f, MOV, R_LS, XYZ, to, last);
        if (!part && !k->n) { o2(f, MUL, R_LP, XYZ, num(b + 2), one(r_(R_L), 3), 0); o2(f, ADD, R_LP, XYZ, r_(R_LP), num(FPN_ONE), 1); break; }     // one light, all of it: its ambient and the scene's are one number
        o2(f, MUL, R_X, XYZ, num(b + 2), one(r_(R_L), 3), 0); o2(f, ADD, R_X, XYZ, r_(R_X), num(b + 3), 0);
        if (part) { if (li) mad(f, R_LP, XYZ, r_(R_X), one(r_(R_A), 3), r_(R_LP), 0); else o2(f, MUL, R_LP, XYZ, r_(R_X), one(r_(R_A), 3), 0); } else if (li) o2(f, ADD, R_LP, XYZ, r_(R_LP), r_(R_X), 0); else o1(f, MOV, R_LP, XYZ, r_(R_X), 0);
        if (last) o2(f, ADD, R_LP, XYZ, r_(R_LP), num(FPN_AMBIENT), 1);
    }
    if (c0 & 4) o1(f, MOV, R_LP, W, one(r_(R_LP), 3), 1); if (c0 & 8) o1(f, MOV, R_LS, W, one(r_(R_LS), 3), 1);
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
// The RSX works on fewer pixels at a time the more registers a program has, whether they are in use at once or not. So what
// is written above, with a register for each purpose, is gone through again: what nothing reads is left out, a plain copy is
// made by using the same register for both, and registers are given out anew, the lowest that is free.
enum { REGS = 32, MOST = 1024 };
typedef struct { int from, to, same, reg; } Span;
static int top_of(Span *s, int i) { while (s[i].same != i) i = s[i].same = s[s[i].same].same; return i; }
static uint8_t parts_read(int op, uint32_t a, int m) {
    int n = 0, r = 0; switch (op) { case KIL: return 0; case DP3: n = 3; break; case DP4: n = 4; break; case RCP: case RSQ: case LG2: n = 1; break; case TEX: n = 2; break; }
    for (int c = 0; c < 4; c++) if (n ? c < n : m >> c & 1) r |= 1 << (a >> (9 + 2 * c) & 3); return r;
}
static int operands(int op) { switch (op) { case KIL: return 0; case MOV: case TEX: case RCP: case RSQ: case LG2: case FRC: case FLR: return 1; case MAD: return 3; } return 2; }
// The program taken apart: words, the number its constant is (or -1), and gone: 1 not needed, 2 has a constant
static uint32_t w[MOST][8]; static int num_of[MOST], n; static uint8_t gone[MOST], live[MOST + 1][REGS];
#define OP(i) ((int)(w[i][0] >> 24 & 63))
#define TO(i) ((int)(w[i][0] >> 1 & 63))
#define MASK(i) ((int)(w[i][0] >> 9 & 15))
#define NOWHERE(i) (w[i][0] >> 30 & 1)
#define SAT(i) (w[i][0] >> 31)
#define SETS_CC(i) (w[i][0] >> 8 & 1)
#define SCALE(i) (w[i][2] >> 28 & 7)
typedef struct { int type, reg, swz, neg, abs; } Src;
static Src get(int i, int j) { uint32_t v = w[i][1 + j]; return (Src){ v & 3, v >> 2 & 63, v >> 9 & 255, v >> 17 & 1, j ? v >> 18 & 1 : v >> 29 & 1 }; }
static void set_src(int i, int j, Src s) { uint32_t a = j ? 1u << 18 : 1u << 29; w[i][1 + j] = (w[i][1 + j] & ~(0x3ffffu | a)) | (uint32_t)s.type | (uint32_t)s.reg << 2 | (uint32_t)s.swz << 9 | (uint32_t)s.neg << 17 | (s.abs ? a : 0); }
static int through(int first, int then) { int z = 0; for (int c = 0; c < 4; c++) z |= (first >> 2 * (then >> 2 * c & 3) & 3) << 2 * c; return z; }
static int has_type(int i, int t) { for (int j = 0; j < operands(OP(i)); j++) if ((int)(w[i][1 + j] & 3) == t) return 1; return 0; }
static int input_of(int i) { return w[i][0] >> 13 & 15; }
static int writes(int i, int r) { return gone[i] & 1 || OP(i) == KIL || NOWHERE(i) || TO(i) != r ? 0 : MASK(i); }
static int reads(int i, int r) { int m = 0; if (gone[i] & 1) return 0; for (int j = 0; j < operands(OP(i)); j++) if (!(w[i][1 + j] & 3) && (int)(w[i][1 + j] >> 2 & 63) == r) m |= parts_read(OP(i), w[i][1 + j], MASK(i)); return m; }
static int spoils(int k, int i) { if (gone[k] & 1 || OP(k) == KIL || NOWHERE(k)) return 0; return writes(k, TO(k)) & reads(i, TO(k)); }     // k writes what i reads
static int same_constant(int a, int b) { return num_of[a] == num_of[b] && (num_of[a] >= 0 || !memcmp(w[a] + 4, w[b] + 4, 16)); }
static void take_constant(int to, int from) { memcpy(w[to] + 4, w[from] + 4, 16); num_of[to] = num_of[from]; gone[to] |= 2; }
static int fits(int i, int j) { return !(has_type(i, 1) && has_type(j, 1) && input_of(i) != input_of(j)) && !(has_type(i, 2) && has_type(j, 2) && !same_constant(i, j)); }     // an instruction reads one input and one constant
// backwards: which parts of which registers are still read. The result is register 0
static void find_live(void) {
    memset(live[n], 0, REGS); live[n][0] = ALL;
    for (int i = n - 1; i >= 0; i--) {
        memcpy(live[i], live[i + 1], REGS); if (gone[i] & 1) continue; int m = MASK(i), d = TO(i), sets = SETS_CC(i);
        if (OP(i) != KIL && !NOWHERE(i)) {
            int need = m & live[i + 1][d]; if (!need && !sets) { gone[i] |= 1; continue; }
            if (!sets) { m = need; w[i][0] = (w[i][0] & ~(15u << 9)) | (uint32_t)m << 9; } live[i][d] &= ~m;
        }
        for (int j = 0, q = operands(OP(i)); j < q; j++) if (!(w[i][1 + j] & 3)) live[i][w[i][1 + j] >> 2 & 63] |= parts_read(OP(i), w[i][1 + j], m);
    }
}
// what reads a copy reads what was copied
static void read_through(void) {
    for (int i = 0; i < n; i++) {
        if (gone[i] & 1 || OP(i) != MOV || SAT(i) || SCALE(i) || SETS_CC(i) || NOWHERE(i)) continue;
        Src s = get(i, 0); int d = TO(i), m = MASK(i); if (!s.type && s.reg == d) continue;
        for (int k = i + 1; k < n && m; k++) {
            if (gone[k] & 1) continue;
            for (int j = 0, q = operands(OP(k)); j < q; j++) {
                Src t = get(k, j); if (t.type || t.reg != d || parts_read(OP(k), w[k][1 + j], MASK(k)) & ~m) continue;
                if (s.type == 1 && has_type(k, 1) && input_of(k) != input_of(i)) continue; if (s.type == 2 && (OP(k) == TEX || (has_type(k, 2) && !same_constant(k, i)))) continue;
                Src u = { s.type, s.reg, through(s.swz, t.swz), t.abs ? t.neg : t.neg ^ s.neg, t.abs | s.abs }; set_src(k, j, u);
                if (s.type == 1) w[k][0] = (w[k][0] & ~(15u << 13)) | (uint32_t)input_of(i) << 13; if (s.type == 2) take_constant(k, i);
            }
            m &= ~writes(k, d); if (!s.type) { int over = writes(k, s.reg); for (int c = 0; c < 4; c++) if (over >> (s.swz >> 2 * c & 3) & 1) m &= ~(1 << c); }
        }
    }
}
// what is between 0 and 1 already does not have to be kept there
static void drop_limits(void) {
    uint8_t in[REGS]; memset(in, 0, sizeof in);
    for (int i = 0; i < n; i++) {
        if (gone[i] & 1 || OP(i) == KIL) continue; int op = OP(i), all = ALL, part[2] = { 0, 0 };
        for (int j = 0; j < 2 && j < operands(op); j++) {
            Src s = get(i, j); int m = 0; if (!s.type) m = in[s.reg]; else if (s.type == 2) { if (num_of[i] >= 0) m = num_of[i] <= FPN_FOG ? ALL : 0; else for (int c = 0; c < 4; c++) { float v; memcpy(&v, &w[i][4 + c], 4); if (v >= 0 && v <= 1) m |= 1 << c; } }
            if (!s.neg) for (int c = 0; c < 4; c++) if (m >> (s.swz >> 2 * c & 3) & 1) part[j] |= 1 << c;
        }
        int good = op == TEX ? ALL : op == MOV ? part[0] : op == MUL ? part[0] & part[1] : op == MIN || op == MAX ? part[0] & part[1] : op >= SLT && op <= SEQ ? ALL : 0; if (SCALE(i) && SCALE(i) < 5) good = 0;
        if (SAT(i) && !(MASK(i) & ~good)) w[i][0] &= ~(1u << 31); if (SAT(i)) good = all;
        if (!NOWHERE(i)) in[TO(i)] = (in[TO(i)] & ~MASK(i)) | (MASK(i) & good);
    }
}
// two that do the same to different parts of a register become one
static int join(int a, int b, int to) {
    if (OP(a) != OP(b) || TO(a) != TO(b) || MASK(a) & MASK(b) || SAT(a) != SAT(b) || SCALE(a) != SCALE(b) || SETS_CC(a) || SETS_CC(b) || NOWHERE(a) || NOWHERE(b) || !fits(a, b)) return 0;
    int op = OP(a), q = operands(op), order[3] = { 0, 1, 2 }; if (!(op == MOV || op == MUL || op == ADD || op == MAD || op == MIN || op == MAX)) return 0;
    for (int turn = 0; turn < 2; turn++) {
        int ok = 1; if (turn) { if (op == MOV) return 0; order[0] = 1; order[1] = 0; }
        for (int j = 0; j < q; j++) { Src x = get(a, j), y = get(b, order[j]); if (x.type != y.type || (!x.type && x.reg != y.reg) || x.neg != y.neg || x.abs != y.abs) ok = 0; }
        if (!ok) continue;
        Src r[3]; for (int j = 0; j < q; j++) { Src x = get(a, j), y = get(b, order[j]); r[j] = x; for (int c = 0; c < 4; c++) if (MASK(b) >> c & 1) r[j].swz = (r[j].swz & ~(3 << 2 * c)) | (y.swz & 3 << 2 * c); }
        int m = MASK(a) | MASK(b), other = to == a ? b : a; for (int j = 0; j < q; j++) set_src(to, j, r[j]); w[to][0] = (w[to][0] & ~(15u << 9)) | (uint32_t)m << 9; gone[other] |= 1; return 1;
    }
    return 0;
}
static void join_parts(void) {
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n && !(gone[i] & 1); j++) {
        if (gone[j] & 1 || TO(j) != TO(i) || OP(j) != OP(i) || OP(i) == KIL) continue; int d = TO(i), up = !spoils(i, j), down = !(reads(j, d) & MASK(i));
        for (int k = i + 1; k < j; k++) { if (gone[k] & 1) continue; if (spoils(k, j) || (reads(k, d) | writes(k, d)) & MASK(j)) up = 0; if (spoils(k, i) || (reads(k, d) | writes(k, d)) & MASK(i)) down = 0; }
        if (up) join(i, j, i); else if (down) join(i, j, j);
    }
}
// a product that is only added to something: one instruction
static void join_sums(void) {
    for (int j = 0; j < n; j++) {
        if (gone[j] & 1 || OP(j) != ADD) continue;
        for (int q = 0; q < 2; q++) {
            Src s = get(j, q), other = get(j, 1 - q); if (s.type || s.abs) continue; int c = parts_read(ADD, w[j][1 + q], MASK(j)), i = j - 1; while (i >= 0 && !(writes(i, s.reg) & c)) i--;
            if (i < 0 || OP(i) != MUL || c & ~MASK(i) || SAT(i) || SCALE(i) || SETS_CC(i) || !fits(i, j) || (!other.type && other.reg == s.reg && parts_read(ADD, w[j][2 - q], MASK(j)) & c)) continue;
            int ok = !(live[j + 1][s.reg] & c & ~writes(j, s.reg)) && !spoils(i, i); for (int k = i + 1; k < j; k++) if (spoils(k, i) || reads(k, s.reg) & c) ok = 0; if (!ok) continue;
            Src a = get(i, 0), b = get(i, 1); a.swz = through(a.swz, s.swz); b.swz = through(b.swz, s.swz); a.neg ^= s.neg;
            if (has_type(i, 1)) w[j][0] = (w[j][0] & ~(15u << 13)) | (uint32_t)input_of(i) << 13; if (has_type(i, 2)) take_constant(j, i);
            w[j][0] = (w[j][0] & ~(63u << 24)) | (uint32_t)MAD << 24; set_src(j, 0, a); set_src(j, 1, b); set_src(j, 2, other); find_live(); break;
        }
    }
}
static void pack(FpCode *o) {
    static int in[MOST][3], out[MOST]; static Span sp[MOST + REGS]; int ns = 0, p = 0; n = 0;
    for (int i = 0; i < o->n; n++) {
        if (n == MOST) return;
        int k = 0; memset(w[n], 0, sizeof w[n]); for (int j = 0; j < 4; j++) { w[n][j] = halves(o->w[i + j]); if (j && (w[n][j] & 3) == 2) k = 1; } if (k) for (int j = 4; j < 8; j++) w[n][j] = halves(o->w[i + j]); gone[n] = k ? 2 : 0;
        num_of[n] = p < o->patches && o->patch[p].word == i + 4 ? o->patch[p++].id : -1; i += k ? 8 : 4;
    }
    w[n - 1][0] &= ~1u; find_live(); for (int t = 0; t < 4; t++) { read_through(); drop_limits(); find_live(); join_parts(); find_live(); join_sums(); }
    // forwards: a span is from where a register is first written to where nothing in it is needed any more
    int cur[REGS]; for (int r = 0; r < REGS; r++) { cur[r] = -1; if (live[0][r]) { sp[ns] = (Span){ -1, -1, ns, -1 }; cur[r] = ns++; } }
    for (int i = 0; i < n; i++) {
        if (gone[i] & 1) continue;
        for (int j = 0, q = operands(OP(i)); j < q; j++) { in[i][j] = -1; if (!(w[i][1 + j] & 3)) { int r = w[i][1 + j] >> 2 & 63; if (cur[r] < 0) { sp[ns] = (Span){ -1, i, ns, -1 }; cur[r] = ns++; } in[i][j] = cur[r]; sp[cur[r]].to = i; } }
        out[i] = -1; if (OP(i) == KIL || NOWHERE(i)) continue;
        int d = TO(i); if (!live[i][d]) { sp[ns] = (Span){ i, i, ns, -1 }; cur[d] = ns++; } else if (!(live[i + 1][d] & ~MASK(i))) { // all that is needed later is written here
            sp[ns] = (Span){ i, i, ns, -1 }; cur[d] = ns++; }
        out[i] = cur[d]; if (sp[cur[d]].to < i) sp[cur[d]].to = i;
    }
    if (cur[0] < 0) return; sp[cur[0]].to = n; int result = cur[0];
    // a copy of something not needed after it: one register for both
    for (int i = 0; i < n; i++) {
        if (gone[i] & 1 || OP(i) != MOV || w[i][1] & 3 || w[i][0] >> 31 || w[i][0] >> 8 & 1 || w[i][1] >> 17 & 1 || w[i][1] >> 29 & 1 || w[i][2] >> 28 & 7 || out[i] < 0) continue;
        int m = MASK(i), ok = 1; for (int c = 0; c < 4; c++) if (m >> c & 1 && (int)(w[i][1] >> (9 + 2 * c) & 3) != c) ok = 0;
        int a = top_of(sp, in[i][0]), b = top_of(sp, out[i]); if (!ok || (a != b && (sp[a].to != i || sp[b].from != i))) continue;
        int last = 1; for (int j = i + 1; j < n; j++) if (!(gone[j] & 1)) last = 0;
        if (last) { int p = i - 1; while (p >= 0 && gone[p] & 1) p--; if (p < 0 || OP(p) == KIL || NOWHERE(p)) continue; }      // the last one has to be one that writes
        if (a != b) { sp[a].to = sp[b].to; sp[b].same = a; } gone[i] |= 1;
    }
    int order[MOST + REGS], no = 0; result = top_of(sp, result); sp[result].reg = 0;
    for (int i = 0; i < ns; i++) if (sp[i].same == i && i != result) { int j = no++; while (j && sp[order[j - 1]].from > sp[i].from) { order[j] = order[j - 1]; j--; } order[j] = i; }
    for (int x = 0; x < no; x++) {
        Span *s = &sp[order[x]]; uint64_t taken = s->to > sp[result].from && s->from < sp[result].to ? 1 : 0; if (s->from == sp[result].from) taken |= 1;
        for (int y = 0; y < x; y++) { Span *t = &sp[order[y]]; if ((s->to > t->from && s->from < t->to) || s->from == t->from) taken |= 1ull << t->reg; }
        s->reg = 0; while (taken >> s->reg & 1) s->reg++;
    }
    // written out again in place: it only gets shorter
    int to = 0, np = 0, end = 0; o->regs = 2;
    for (int i = 0; i < n; i++) {
        if (gone[i] & 1) continue; int words = 8, num = num_of[i];
        if (out[i] >= 0) { int r = sp[top_of(sp, out[i])].reg; w[i][0] = (w[i][0] & ~(63u << 1)) | (uint32_t)r << 1; if (r >= o->regs) o->regs = r + 1; }
        for (int j = 0, q = operands(OP(i)); j < 3; j++) { if (w[i][1 + j] & 3) continue; int r = j < q ? sp[top_of(sp, in[i][j])].reg : 0; w[i][1 + j] = (w[i][1 + j] & ~(63u << 2)) | (uint32_t)r << 2; if (r >= o->regs) o->regs = r + 1; }
        int k = 0; for (int j = 1; j < 4; j++) if ((w[i][j] & 3) == 2) k = 1; if (!k) words = 4;
        if (k && num >= 0) { o->patch[np].word = to + 4; o->patch[np++].id = num; }
        end = to; for (int j = 0; j < 4; j++) o->w[to++] = halves(w[i][j]); for (int j = 4; j < words; j++) o->w[to++] = halves(w[i][j]);
    }
    o->n = to; o->patches = np; o->w[end] |= halves(1);
}
int fp_build(FpCode *o, const FpKey *k) {
    memset(o, 0, sizeof *o); o->regs = 2; F f_ = { o, k, 0 }, *f = &f_;
    // what the lighting does not need is read after it, and holds no register meanwhile
    for (int late = 0; late < 2; late++) {
    if (late && k->light) lighting(f);
    for (int u = 0; u < 3; u++) if (k->tex >> u & 1 && late == !(k->light && k->c0 >> 28 & 3 && (int)(k->c0 >> 22 & 3) == u)) {
        int second = u == 1 || (u == 2 && k->tex >> 13 & 1); S uv = u == 2 && !second ? in_(I_TC + 1) : in_(I_TC);
        o->vary |= u == 2 && !second ? VPO_UV2 : VPO_UV01; if (second) uv = pick(uv, 2, 3, 2, 3);
        tex(f, R_T0 + u, u, uv);
        // the border's colour where the 3DS has one: the RSX has its own, set with the texture
    }
    }
    // stages at the end that only hand on what they were given are left out
    int last = 5; while (last > 0 && (k->src[last] & 0xf000f) == 0xf000f && !(k->op[last] & 0x700f) && !(k->comb[last] & 0xf000f) && !(k->scale[last] & 0x30003)) last--;
    int buffered = 0; for (int i = 1; i <= last; i++) for (int q = 0; q < 3; q++) if ((k->src[i] >> 4 * q & 15) == 13 || (k->src[i] >> (16 + 4 * q) & 15) == 13) buffered = i;
    if (buffered) o1(f, MOV, R_NEXT, ALL, num(FPN_BUF), 0);
    for (int i = 0; i <= last; i++) {
        uint32_t src = k->src[i], ops = k->op[i], cr = k->comb[i] & 15, ca = k->comb[i] >> 16 & 15; S c[3], a[3]; uint32_t from[3]; int used = 0;
        static const uint8_t uses[16] = { 1, 3, 3, 3, 7, 3, 3, 3, 7, 7, 1, 1, 1, 1, 1, 1 };
        for (int q = 0; q < 3; q++) {
            uint32_t sc = src >> 4 * q & 15; if (!i && sc == 15) sc = src >> 8 & 15;
            if (uses[cr] >> q & 1) c[q] = operand(f, source(f, i, sc), ops >> 4 * q & 15, 0, R_A + q, XYZ);
            from[q] = sc;
        }
        for (int q = 0; q < 3; q++) {
            uint32_t sa = src >> (16 + 4 * q) & 15; if (!i && sa == 15) sa = src >> 24 & 15; int d = -1; if (cr != 7 && uses[ca] >> q & 1 && ops >> (12 + 4 * q) & 1) for (int p = 0; p < 3; p++) if (uses[cr] >> p & 1 && from[p] == sa && ops >> 4 * p & 1 && !(used >> p & 1)) { d = R_A + p; used |= 1 << p; break; }
            for (int p = 0; d < 0 && p < 3; p++) if (!(used >> p & 1)) { d = R_A + p; if (cr != 7 && uses[ca] >> q & 1 && ops >> (12 + 4 * q) & 1) used |= 1 << p; }
            if (cr != 7 && uses[ca] >> q & 1) a[q] = operand(f, source(f, i, sa), ops >> (12 + 4 * q) & 7, 1, d, W);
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
        int fn = k->alpha >> 4 & 7; static const uint8_t t[8] = { 0, 0, SNE, SEQ, SGE, SGE, SLT, SLT }, at[8] = { 0, 0, 2, 2, 0, 1, 1, 0 };    // where the pixel goes
        if (!fn) o1(f, MOV, R_X, X, k1(1), 2);
        else if (fn > 3) o2(f, t[fn], R_X, X, one(r_(R_PREV), 3), one(num(FPN_ALPHA), at[fn]), 2);
        else { mad(f, R_X, X, one(r_(R_PREV), 3), k1(255), k1(.5f), 0); o1(f, FLR, R_X, X, one(r_(R_X), 0), 0); o2(f, t[fn], R_X, X, one(r_(R_X), 0), one(num(FPN_ALPHA), at[fn]), 2); }
        put(f, KIL, -1, 0, r_(0), r_(0), r_(0), 0, 0, 4); o->kill = 1;
    }
    if ((k->buffer & 7) == 5) {     // fog, by the 3DS's own depth: coordinate 1's w is z, coordinate 3's is w
        o->vary |= VPO_UV2 | VPO_VIEW;
        S z = one(in_(I_TC + 1), 3), w = one(in_(I_TC + 3), 3), n = num(FPN_DEPTH);
        if (!k->wbuffer) { o1(f, RCP, R_X, X, w, 0); o2(f, MUL, R_X, X, z, one(r_(R_X), 0), 0); mad(f, R_Y, X | Y, one(r_(R_X), 0), pick(n, 0, 3, 3, 3), pick(n, 1, 2, 2, 2), 0); }
        else { o2(f, MUL, R_X, X, w, one(n, 1), 0); mad(f, R_X, X, z, one(n, 0), one(r_(R_X), 0), 0); o2(f, ADD, R_Y, X, one(r_(R_X), 0), one(n, 3), 0); o1(f, MOV, R_Y, Y, one(n, 2), 0); }
        tex(f, R_Y, 3, r_(R_Y)); o1(f, MOV, R_FD, X, one(r_(R_Y), 0), 0);
        o2(f, ADD, R_X, XYZ, r_(R_PREV), neg(num(FPN_FOG)), 0); mad(f, R_PREV, XYZ, r_(R_X), one(r_(R_FD), 0), num(FPN_FOG), 0);
    }
    if (o->why) return 0;
    o1(f, MOV, R_PREV, ALL, r_(R_PREV), 0); o->w[f->last] |= halves(1); if (!o->why) pack(o); return !o->why;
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
// where in its table a pixel's fog is: scale and offset of z / w; or, with depth in w, those of z and w, and what is added
static void fog_place(float *n, const uint32_t *r) {
    float a = pica_f24(r[0x4D]), b = pica_f24(r[0x4E]), c = 0; if (r[0xE0] >> 16 & 1) { a = -a; b = -b; c = 1; }
    a *= 128.f / TW; b *= 128.f / TW; c = (c * 128 + .5f) / TW; n[0] = a; n[2] = 24.5f / 32; if (r[0x6D] & 1) { n[1] = b + c; n[3] = 0; } else { n[1] = b; n[3] = c; }
}
void fp_numbers(float n[FPN_COUNT][4], const uint32_t *r) {
    static const uint8_t at[6] = { 0xC3, 0xCB, 0xD3, 0xDB, 0xF3, 0xFB }; for (int i = 0; i < 6; i++) bytes(n[i], r[at[i]]);
    bytes(n[FPN_BUF], r[0xFD]); bytes(n[FPN_FOG], r[0xE1]); { float a = r[0x104] >> 8 & 255; n[FPN_ALPHA][0] = (a - .5f) / 255; n[FPN_ALPHA][1] = (a + .5f) / 255; n[FPN_ALPHA][2] = n[FPN_ALPHA][3] = a; }
    fog_place(n[FPN_DEPTH], r); tens(n[FPN_AMBIENT], r[0x1C0]);
    // The lights are seldom changed between two draws, and making numbers of them is slow
    static uint32_t was[8][12]; static float (*whose)[4]; int all = whose != n; whose = n;
    for (int l = 0; l < 8; l++) {
        const uint32_t *b = r + 0x140 + 16 * l; float (*o)[4] = n + FPN_LIGHT + FPN_EACH * l; if (!all && !memcmp(was[l], b, sizeof was[l])) continue; memcpy(was[l], b, sizeof was[l]); for (int c = 0; c < 4; c++) tens(o[c], b[c]);
        o[4][0] = small(b[4] & 0xffff, 5, 10); o[4][1] = small(b[4] >> 16, 5, 10); o[4][2] = small(b[5] & 0xffff, 5, 10); o[4][3] = 0;
        for (int c = 0; c < 3; c++) { uint32_t v = (c == 2 ? b[7] : b[6] >> 16 * c) & 0x1fff; o[5][c] = ((int)(v ^ 0x1000) - 0x1000) / 2047.f; } o[5][3] = 0;
        o[6][0] = small(b[10] & 0xfffff, 7, 12); o[6][1] = small(b[11] & 0xfffff, 7, 12); o[6][0] = (o[6][0] * 256 + .5f) / TW; o[6][1] *= 256.f / TW; o[6][2] = (16 + l + .5f) / 32; o[6][3] = 0;     // where it is in its table
        float len = o[4][0] * o[4][0] + o[4][1] * o[4][1] + o[4][2] * o[4][2]; len = 1 / sqrtf(len > 1e-20f ? len : 1e-20f); for (int c = 0; c < 3; c++) o[7][c] = o[4][c] * len; o[7][3] = 0;
    }
    { const float *a = n[FPN_LIGHT + FPN_EACH * (r[0x1D9] & 7) + 3]; for (int c = 0; c < 3; c++) n[FPN_ONE][c] = n[FPN_AMBIENT][c] + a[c]; n[FPN_ONE][3] = 0; }
}
static uint32_t half(float v) {         // a number of 16 bits, rounded
    union { float f; uint32_t u; } b = { v }; uint32_t s = b.u >> 16 & 0x8000; int e = (int)(b.u >> 23 & 255) - 112; uint32_t m = b.u & 0x7fffff; if (e <= 0) return s | (uint32_t)(fabsf(v) * 16777216.f + .5f); return s | (((uint32_t)e << 10 | m >> 13) + (m >> 12 & 1));
}
// from 0, from -128, from -128, from 0: the same whichever end the four are counted from
static void pair(uint32_t *t, float v, float d) { uint32_t a = half(v), b = half(d); t[0] = a << 16 | b; t[1] = b << 16 | a; }
void fp_table(uint32_t *t, const uint32_t *light) {
    static float v[256]; float end[2]; for (int i = 0; i < 256; i++) { uint32_t e = light[i]; v[i] = (e & 0xfff) / 4095.f; if (i == 255 || i == 127) { int d = e >> 12 & 0x7ff; if (e >> 23 & 1) d = -d; end[i == 127] = v[i] + d / 2047.f; } }
    for (int i = 0; i < 256; i++) pair(t + 2 * i, v[i], v[(i + 128) & 255]); for (int i = 256; i < TW; i++) pair(t + 2 * i, end[0], end[1]);
}
void fp_fog(uint32_t *t, const uint32_t *fog) { float v = 0; for (int i = 0; i < TW; i++) { if (i < 128) v = (fog[i] >> 13 & 0x7ff) / 2047.f; else if (i == 128) { int d = fog[127] & 0x1fff; if (d >= 0x1000) d -= 0x2000; v += d / 2047.f; v = v < 0 ? 0 : v > 1 ? 1 : v; } pair(t + 2 * i, v, v); } }
void fp_tables(uint32_t *t, const uint32_t light[24][256], const uint32_t fog[128]) { for (int l = 0; l < 24; l++) fp_table(t + l * 2 * TW, light[l]); fp_fog(t + 24 * 2 * TW, fog); }
void fp_copy(FpCode *o) { memset(o, 0, sizeof *o); o->regs = 2; FpKey k; memset(&k, 0, sizeof k); F f = { o, &k, 0 }; tex(&f, R_PREV, 0, in_(I_TC)); o->w[f.last] |= halves(1); }
void fp_show(FpCode *o) {
    memset(o, 0, sizeof *o); o->regs = 2; FpKey k; memset(&k, 0, sizeof k); F f = { o, &k, 0 }; tex(&f, R_T0, 0, in_(I_TC));
    for (int i = 0; i < 3; i++) o2(&f, DP3, R_T1, X << i, r_(R_T0), num(i), 0); mad(&f, R_T1, XYZ, one(r_(R_T0), 3), num(4), r_(R_T1), 0); o2(&f, ADD, R_PREV, XYZ, r_(R_T1), num(3), 1); o1(&f, MOV, R_PREV, W, r_(R_T0), 0); o->w[f.last] |= halves(1);
}
void fp_paint(FpCode *o) { memset(o, 0, sizeof *o); o->regs = 2; FpKey k; memset(&k, 0, sizeof k); F f = { o, &k, 0 }; tex(&f, R_T0, 0, in_(I_TC)); o2(&f, MUL, R_PREV, ALL, r_(R_T0), num(0), 0); o->w[f.last] |= halves(1); }
