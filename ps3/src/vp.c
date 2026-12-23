// A PICA200 vertex program, written out for the RSX. What is known per draw (booleans, loop counts, calls) is followed
// here; what depends on the vertex becomes a condition on each instruction, so the result never branches.
// What each instruction means follows 3DNewLand's native/runtime/pica_sw.c (GPL-3.0-or-later).
#include "vp.h"
#include <string.h>
enum { MOV = 1, MUL, ADD, MAD, DP3, DPH, DP4, MIN = 9, MAX, SLT, SGE, ARL, FLR = 15, SEQ, SGT = 18, SLE, SNE };
enum { RCP = 2, RSQ = 4, LG2 = 13, EX2 = 14 };
enum { T_TEMP = 1, T_IN, T_CONST };
// temporaries: 0-15 the program's, 16-31 what it puts out, then ours
enum { R_OUT = 16, R_CC = 32 /* its two flags */, R_S0, R_S1, R_S2, R_P /* .. one for each level of conditions */, P_MAX = 9 };
_Static_assert(R_P + P_MAX <= 48, "the RSX has 48");
#define ID 0x1B
typedef struct { uint8_t type, swz, neg; int8_t rel; int16_t idx; } S;
typedef struct { VpCode *o; const uint32_t *prog, *swz, *reg; int level, aL, steps, cc_ok; const VpIn *in; uint32_t used; int8_t out[16], att[16]; int outs, atts; } B;
static S sr(int type, int idx, int swz) { S s = { (uint8_t)type, (uint8_t)swz, 0, -1, (int16_t)idx }; return s; }
static S tmp(int i, int swz) { return sr(T_TEMP, i, swz); }
static S k(int c) { return sr(T_CONST, VPC_K, c * 0x55); }
static S none(void) { return sr(T_IN, 0, ID); }
static S minus(S s) { s.neg ^= 1; return s; }
static uint32_t bits(S s) {
    return s.type | (s.type == T_TEMP ? (uint32_t)s.idx << 2 : 0) | (s.swz & 3u) << 8 | (s.swz >> 2 & 3u) << 10 | (s.swz >> 4 & 3u) << 12 | (s.swz >> 6 & 3u) << 14 | (uint32_t)s.neg << 16;
}
// out: 0 a temporary, 1 a result, 2 the condition; cond: only where the condition holds
static void put(B *b, int vec, int sca, int out, int d, int mask, S s0, S s1, S s2, int cond) {
    VpCode *o = b->o; if (o->n >= VP_MAX) { o->why = "too long"; return; }
    S s[3] = { s0, s1, s2 }; uint32_t input = 0, constant = 0, rel = 0, as = 0;
    for (int i = 0; i < 3; i++) {
        if (s[i].type == T_IN) { if (s[i].idx) input = s[i].idx; }
        if (s[i].type == T_CONST) { constant = s[i].idx; if (s[i].rel >= 0) { rel = 1; as = s[i].rel; } }
    }
    uint32_t a = bits(s0), c = bits(s1), e = bits(s2), *w = o->w[o->n++];
    w[0] = as | (cond ? 0 : 3u << 2 | 2u << 4 | 1u << 6) | (cond ? 5u << 10 | 1u << 13 : 7u << 10) | (out == 2 ? 1u << 14 | 1u << 29 : 0) | (vec && !out ? (uint32_t)d : 0x3F) << 15 | (out == 1 ? 1u << 30 : 0);
    w[1] = a >> 9 | input << 8 | constant << 12 | (uint32_t)vec << 22 | (uint32_t)sca << 27;
    w[2] = e >> 11 | c << 6 | (a & 0x1FF) << 23;
    w[3] = rel << 1 | (out == 1 ? (uint32_t)d : 0x1F) << 2 | (sca ? (uint32_t)d : 0x3F) << 7 | (uint32_t)mask << (sca ? 17 : 13) | (e & 0x7FF) << 21;
}
static void op1(B *b, int op, int d, int m, S x, int c) { put(b, op, 0, 0, d, m, x, none(), none(), c); }
static void op2(B *b, int op, int d, int m, S x, S y, int c) { if (op == ADD) put(b, op, 0, 0, d, m, x, none(), y, c); else put(b, op, 0, 0, d, m, x, y, none(), c); }
static void mad(B *b, int d, int m, S x, S y, S z, int c) { put(b, MAD, 0, 0, d, m, x, y, z, c); }
static void scalar(B *b, int op, int d, int m, S x, int c) { put(b, 0, op, 0, d, m, none(), none(), x, c); }
// the condition the instructions of this level hang on, where it is not the one set last
static int guard(B *b) {
    if (!b->level) return 0;
    if (!b->cc_ok) { put(b, MOV, 0, 2, 0, 8, tmp(R_P + b->level, 0), none(), none(), 0); b->cc_ok = 1; }
    return 1;
}
static S src(B *b, uint32_t i, uint32_t swz, uint32_t neg, uint32_t rel) {
    S s;
    if (i < 16) { b->used |= 1u << i; if (b->att[i] >= 0) s = tmp(b->att[i], swz); else { s = sr(T_IN, i, swz); b->o->inputs |= 1u << i; } }
    else if (i < 32) s = tmp(i - 16, swz);
    else { s = sr(T_CONST, i - 32, swz); if (rel == 3) s.idx += b->aL; else if (rel) s.rel = rel - 1; if (s.idx > 95) { s = k(1); } }
    s.neg = neg; return s;
}
// one attribute and one constant to an instruction: the others go through a temporary
static void legal(B *b, S *s, int n) {
    int spare = R_S0;
    for (int type = T_IN; type <= T_CONST; type++) for (int i = 0, first = -1; i < n; i++) {
        if (s[i].type != type) continue;
        if (first < 0 || (s[i].idx == s[first].idx && s[i].rel == s[first].rel)) { if (first < 0) first = i; continue; }
        S f = s[i]; f.swz = ID; f.neg = 0; op1(b, MOV, spare, 15, f, 0); s[i].type = T_TEMP; s[i].idx = spare++; s[i].rel = -1;
    }
    // attribute 0 is also what stands in an unused place, so it cannot go with another one
}
static int run(B *b, uint32_t pc, uint32_t end, int depth);
// results take temporaries from 16 up as they are met, attributes that need putting right from 31 down
static int result(B *b, int i) { if (b->out[i] < 0) { b->out[i] = R_OUT + b->outs++; if (b->outs + b->atts > 16) b->o->why = "too many registers"; } return b->out[i]; }
static void attributes(B *b, uint32_t used) {
    for (int i = 0; i < 16; i++) {
        const VpIn *v = &b->in[i]; if (!(used >> i & 1) || !v->n) continue;
        int t = 31 - b->atts++, m = 15 & ~(15 >> v->n); b->o->inputs |= 1u << i; op1(b, MOV, t, m, sr(T_IN, i, v->swz), 0);
        if (v->sign) { op2(b, SGE, R_S0, m, tmp(t, ID), sr(T_CONST, VPC_BYTE, 0), 0); mad(b, t, m, tmp(R_S0, ID), sr(T_CONST, VPC_BYTE, 0x55), tmp(t, ID), 0); }
        if (m != 15) op1(b, MOV, t, 15 & ~m, sr(T_CONST, VPC_K, 1), 0);      // 0 0 0 1
        b->att[i] = t;
    }
}
// what a condition says, as 1 or 0 in R_S2.x
static void cond(B *b, uint32_t ins) {
    int rx = ins >> 25 & 1, ry = ins >> 24 & 1, op = ins >> 22 & 3;
    S x = tmp(R_CC, 0), y = tmp(R_CC, 0x55);
    if (op != 3) { if (rx) op1(b, MOV, R_S2, 8, x, 0); else op2(b, ADD, R_S2, 8, k(1), minus(x), 0); }
    if (op != 2) { if (ry) op1(b, MOV, R_S2, 4, y, 0); else op2(b, ADD, R_S2, 4, k(1), minus(y), 0); }
    if (op == 0) op2(b, MAX, R_S2, 8, tmp(R_S2, 0), tmp(R_S2, 0x55), 0);
    if (op == 1) op2(b, MUL, R_S2, 8, tmp(R_S2, 0), tmp(R_S2, 0x55), 0);
    if (op == 3) op1(b, MOV, R_S2, 8, tmp(R_S2, 0x55), 0);
}
// a part that only runs where the condition (or its opposite, kept in .y) holds
static int part(B *b, uint32_t from, uint32_t to, int other, int depth) {
    if (from >= to) return 0;
    if (b->level + 1 >= P_MAX) { b->o->why = "conditions too deep"; return 1; }
    int p = R_P + b->level + 1; if (other) op1(b, MOV, p, 8, tmp(p, 0x55), 0);
    b->level++; b->cc_ok = 0; int r = run(b, from, to, depth + 1); b->level--; b->cc_ok = 0;
    if (r) b->o->why = "ends inside a condition";
    return r;
}
static void enter(B *b, uint32_t ins) {      // the next level's conditions: .x holds, .y does not
    cond(b, ins); int p = R_P + b->level + 1; S now = b->level ? tmp(p - 1, 0) : k(1);
    op2(b, ADD, p, 4, k(1), minus(tmp(R_S2, 0)), 0);
    if (b->level) { op2(b, MUL, p, 8, tmp(R_S2, 0), now, 0); op2(b, MUL, p, 4, tmp(p, 0x55), now, 0); } else op1(b, MOV, p, 8, tmp(R_S2, 0), 0);
}
static void compare(B *b, S x, S y, int op, int m, int g) {
    static const uint8_t t[6] = { SEQ, SNE, SLT, SLE, SGT, SGE };
    if (op < 6) op2(b, t[op], R_CC, m, x, y, g); else op1(b, MOV, R_CC, m, k(op == 6), g);
}
static int run(B *b, uint32_t pc, uint32_t end, int depth) {
    if (depth > 12) { b->o->why = "too deep"; return 1; }
    while (pc < end && pc < 4096 && !b->o->why) {
        if (++b->steps > 4096) { b->o->why = "endless"; return 1; }
        uint32_t ins = b->prog[pc], op = ins >> 26, to = ins >> 10 & 0xfff, num = ins & 0xff;
        if (op < 0x20 || op >= 0x2e) {
            int three = op >= 0x30, inv = op >= 0x18 && op <= 0x1b, cmp = op == 0x2e || op == 0x2f; S s[3]; uint32_t d, dest;
            if (three) {
                int low = op < 0x38; uint32_t rel = ins >> 22 & 3; d = b->swz[ins & 31]; dest = ins >> 24 & 31;
                s[0] = src(b, ins >> 17 & 31, d >> 5 & 255, d >> 4 & 1, 0);
                s[1] = src(b, low ? ins >> 12 & 31 : ins >> 10 & 127, d >> 14 & 255, d >> 13 & 1, low ? 0 : rel);
                s[2] = src(b, low ? ins >> 5 & 127 : ins >> 5 & 31, d >> 23 & 255, d >> 22 & 1, low ? rel : 0);
            } else {
                uint32_t rel = ins >> 19 & 3; d = b->swz[ins & 127]; dest = ins >> 21 & 31;
                int one = (op >= 0x0e && op <= 0x13) || op == 5 || op == 6 || op == 7 || op == 0x0b;   // the second operand means nothing
                s[0] = src(b, inv ? ins >> 14 & 31 : ins >> 12 & 127, d >> 5 & 255, d >> 4 & 1, inv ? 0 : rel);
                s[1] = one ? s[0] : src(b, inv ? ins >> 7 & 127 : ins >> 7 & 31, d >> 14 & 255, d >> 13 & 1, inv ? rel : 0);
            }
            legal(b, s, three ? 3 : 2);
            int m = d & 15, r = op == 0x12 || cmp ? 0 : dest < 16 ? result(b, dest) : (int)dest - 16, g = guard(b); pc++;
            if (three) { mad(b, r, m, s[0], s[1], s[2], g); continue; }
            if (cmp) { compare(b, s[0], s[1], ins >> 24 & 7, 8, g); S x = s[0], y = s[1]; compare(b, x, y, ins >> 21 & 7, 4, g); continue; }
            switch (op) {
            case 0x00: op2(b, ADD, r, m, s[0], s[1], g); break;
            case 0x01: op2(b, DP3, r, m, s[0], s[1], g); break;
            case 0x02: op2(b, DP4, r, m, s[0], s[1], g); break;
            case 0x03: case 0x18: op2(b, DPH, r, m, s[0], s[1], g); break;
            case 0x05: s[0].swz = (s[0].swz >> 6 & 3) * 0x55; scalar(b, EX2, r, m, s[0], g); break;
            case 0x06: s[0].swz = (s[0].swz >> 6 & 3) * 0x55; scalar(b, LG2, r, m, s[0], g); break;
            case 0x08: op2(b, MUL, r, m, s[0], s[1], g); break;
            case 0x09: case 0x1a: op2(b, SGE, r, m, s[0], s[1], g); break;
            case 0x0a: case 0x1b: op2(b, SLT, r, m, s[0], s[1], g); break;
            case 0x0b: op1(b, FLR, r, m, s[0], g); break;
            case 0x0c: op2(b, MAX, r, m, s[0], s[1], g); break;
            case 0x0d: op2(b, MIN, r, m, s[0], s[1], g); break;
            case 0x0e: s[0].swz = (s[0].swz >> 6 & 3) * 0x55; scalar(b, RCP, r, m, s[0], g); break;
            case 0x0f: s[0].swz = (s[0].swz >> 6 & 3) * 0x55; scalar(b, RSQ, r, m, s[0], g); break;
            case 0x12: if (m & 12) put(b, ARL, 0, 0, 0, m & 12, s[0], none(), none(), g); break;
            case 0x13: op1(b, MOV, r, m, s[0], g); break;
            default: b->o->why = "an instruction not known here";
            }
            continue;
        }
        switch (op) {
        case 0x21: pc++; break;
        case 0x22: return 1;
        case 0x24: if (run(b, to, to + num, depth + 1)) return 1; pc++; break;
        case 0x25: enter(b, ins); if (part(b, to, to + num, 0, depth)) return 1; pc++; break;
        case 0x26: if (b->reg[0x2B0] >> (ins >> 22 & 15) & 1) if (run(b, to, to + num, depth + 1)) return 1; pc++; break;
        case 0x27: if (b->reg[0x2B0] >> (ins >> 22 & 15) & 1 ? run(b, pc + 1, to, depth + 1) : run(b, to, to + num, depth + 1)) return 1; pc = to + num; break;
        case 0x28: enter(b, ins); if (part(b, pc + 1, to, 0, depth) || part(b, to, to + num, 1, depth)) return 1; pc = to + num; break;
        case 0x29: {
            uint32_t iu = b->reg[0x2B1 + (ins >> 22 & 3)]; int was = b->aL; b->aL = iu >> 8 & 255;
            for (int i = 0; i <= (int)(iu & 255); i++) { if (run(b, pc + 1, to + 1, depth + 1)) return 1; b->aL += (int8_t)(iu >> 16); }
            b->aL = was; pc = to + 1; break; }
        case 0x2c: if (to <= pc || to > end) { b->o->why = "a jump out of its part"; return 1; }
            enter(b, ins); if (part(b, pc + 1, to, 1, depth)) return 1; pc = to; break;
        case 0x2d: if ((b->reg[0x2B0] >> (ins >> 22 & 15) & 1) != (num & 1)) { if (to <= pc) { b->o->why = "a jump back"; return 1; } pc = to; } else pc++; break;
        default: b->o->why = "a flow instruction not known here"; return 1;
        }
    }
    return b->o->why != 0;
}
int vp_build(VpCode *o, const uint32_t *prog, const uint32_t *swz, const uint32_t *reg, uint32_t want, const VpIn in[16]) {
    B b; uint32_t used = 0;
    for (int pass = in ? 0 : 1; pass < 2; pass++) {     // once to see which attributes it reads
        memset(o, 0, sizeof *o); memset(&b, 0, sizeof b); b.o = o; b.prog = prog; b.swz = swz; b.reg = reg; b.in = in; memset(b.out, -1, 16); memset(b.att, -1, 16);
        if (pass && in) attributes(&b, used);
        run(&b, reg[0x2BA] & 0xffff, 4096, 0); if (o->why) return 0;
        used = b.used;
    }
    // where each of the 24 values that leave the program is: a component of one of its outputs, -1 for none
    int8_t at[24]; memset(at, -1, sizeof at);
    for (int i = 0, n = 0; i < 16 && n < (int)(reg[0x4F] & 7); i++) if (reg[0x2BD] >> i & 1) { uint32_t m = reg[0x50 + n++]; for (int c = 0; c < 4; c++) { uint32_t s = m >> (8 * c) & 31; if (s < 24) at[s] = i * 4 + c; } }
    static const int8_t from[6][4] = { { 0, 1, 2, 3 }, { 8, 9, 10, 11 }, { 12, 13, 14, 15 }, { 22, 23, 16, 2 }, { 4, 5, 6, 7 }, { 18, 19, 20, 3 } };
    static const uint8_t bit[6] = { 0, VPO_COL, VPO_UV01, VPO_UV2, VPO_QUAT, VPO_VIEW }, goes[6] = { 0, 1, 7, 8, 9, 10 };
    for (int v = 0; v < 6; v++) {
        if (v && !(want & bit[v])) continue;
        uint32_t left = 15;                 // gathered in R_S0, a move for each output it comes from
        while (left) {
            int c = 0; while (!(left >> (3 - c) & 1)) c++;
            int f = from[v][c], a = at[f], one = f == 3 || f == 11, m = 0, sw = 0;
            for (int j = c; j < 4; j++) { int aj = at[from[v][j]]; if (!(left >> (3 - j) & 1)) continue;
                if (a < 0 ? j == c : aj >= 0 && aj / 4 == a / 4) { m |= 8 >> j; sw |= (a < 0 ? 0 : aj & 3) << (6 - 2 * j); } }
            op1(&b, MOV, R_S0, m, a < 0 ? k(one) : tmp(result(&b, a / 4), sw), 0); left &= ~m;
        }
        if (!v) { for (int r = 0; r < 4; r++) put(&b, DP4, 0, 1, 0, 8 >> r, tmp(R_S0, ID), sr(T_CONST, VPC_FIX + r, ID), none(), 0); continue; }
        if (v == 1) { op2(&b, MAX, R_S0, 15, tmp(R_S0, ID), minus(tmp(R_S0, ID)), 0); op2(&b, MIN, R_S0, 15, tmp(R_S0, ID), k(1), 0); }
        put(&b, MOV, 0, 1, goes[v], 15, tmp(R_S0, ID), none(), none(), 0);
        o->outputs |= v == 1 ? 1u : 1u << (14 + goes[v] - 7);
    }
    if (o->why) return 0;
    o->w[o->n - 1][3] |= 1; return 1;
}
void vp_copy(VpCode *o) {
    memset(o, 0, sizeof *o); B b; memset(&b, 0, sizeof b); b.o = o; put(&b, MOV, 0, 1, 0, 15, sr(T_IN, 0, ID), none(), none(), 0); put(&b, MOV, 0, 1, 7, 15, sr(T_IN, 8, ID), none(), none(), 0);
    o->inputs = 1 | 1 << 8; o->outputs = 1 << 14; o->w[o->n - 1][3] |= 1;
}
