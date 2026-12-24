#include "pica.h"
#include "four.h"
#include <string.h>
Pica pica; int pica_stop; float pica_imm[IMM_MAX][12][4];
#define R pica.reg
static inline float bits(uint32_t v) { union { uint32_t u; float f; } x = { v }; return x.f; }
float pica_f24(uint32_t v) {
    v &= 0xffffff; uint32_t s = v >> 23 << 31, e = v >> 16 & 0x7f;
    if (!(v & 0x7fffff)) return bits(s);
    return bits(s | (e == 0x7f ? 0xffu : e + 64) << 23 | (v & 0xffff) << 7);
}
// A float's bits are kept as a whole number on their way into memory: from one kind of register to the other costs the PS3 a long wait.
typedef uint32_t __attribute__((may_alias)) W;
static inline uint32_t bits24(uint32_t v) { uint32_t s = v >> 23 << 31, e = v >> 16 & 0x7f; return !(v & 0x7fffff) ? s : s | (e == 0x7f ? 0xffu : e + 64) << 23 | (v & 0xffff) << 7; }
static inline void four24(float *to, const uint32_t *w) { W *o = (W *)to; uint32_t a = w[0], b = w[1], c = w[2]; o[3] = bits24(a >> 8); o[2] = bits24((a & 0xff) << 16 | b >> 16); o[1] = bits24((b & 0xffff) << 8 | c >> 24); o[0] = bits24(c & 0xffffff); }
static inline void four32(float *to, const uint32_t *w) { W *o = (W *)to; uint32_t a = w[0], b = w[1], c = w[2], d = w[3]; o[3] = a; o[2] = b; o[1] = c; o[0] = d; }
static void imm_end(void) { if (pica.imm_n) { pica_draw_imm(); pica.imm_n = 0; } }
static void constant(uint32_t v) {
    pica.uni[pica.uni_n++ & 3] = v; int f32 = R[0x2C0] >> 31; if (pica.uni_n < (f32 ? 4u : 3u)) return;
    if (pica.uni_at < 96) { pica.own[pica.uni_at >> 5] |= 1u << (pica.uni_at & 31); float *o = pica.cf[pica.uni_at]; if (f32) four32(o, pica.uni); else four24(o, pica.uni); }
    pica.uni_at++; pica.uni_n = 0;
}
static void write(uint32_t id, uint32_t value, uint32_t mask) {
    static const uint32_t m[16] = { 0, 0xff, 0xff00, 0xffff, 0xff0000, 0xff00ff, 0xffff00, 0xffffff, 0xff000000u, 0xff0000ffu, 0xff00ff00u, 0xff00ffffu, 0xffff0000u, 0xffff00ffu, 0xffffff00u, 0xffffffffu };
    if (id >= 0x300) return;
    if (pica.imm_n && (id < 0x232 || id > 0x235)) { imm_end(); if (pica_stop) return; }
    uint32_t v = R[id] = (R[id] & ~m[mask]) | (value & m[mask]);
    if (id < 0x1C5 && (id < 0x0E6 || id > 0x0EF)) return;
    switch (id) {
    case 0x0E6: pica.fog_at = v & 127; break;
    case 0x0E8 ... 0x0EF: { uint32_t *f = &pica.fog[pica.fog_at++ & 127]; if (*f != v) { *f = v; pica.fog_version++; } break; }
    case 0x1C5: pica.light_at = v & 255; pica.light_kind = v >> 8 & 31; break;
    case 0x1C8 ... 0x1CF: if (pica.light_kind < 24) { uint32_t *l = &pica.light[pica.light_kind][pica.light_at & 255]; if (*l != v) { *l = v; pica.light_version++; pica.light_dirty |= 1u << pica.light_kind; } } pica.light_at++; break;
    case 0x22E: pica_draw(0); break;
    case 0x22F: pica_draw(1); break;
    case 0x232: pica.fixed_at = v & 15; pica.fixed_n = 0; if (pica.fixed_at == 15) pica.imm_attr = 0; break;
    case 0x233 ... 0x235:
        pica.fix[pica.fixed_n++] = v; if (pica.fixed_n < 3) break;
        pica.fixed_n = 0;
        if (pica.fixed_at == 15) { if (pica.imm_attr < 12) four24(pica_imm[pica.imm_n][pica.imm_attr], pica.fix); if (++pica.imm_attr > (R[0x242] & 15)) { pica.imm_attr = 0; if (++pica.imm_n == IMM_MAX) imm_end(); } }
        else { if (pica.fixed_at < 12) four24(pica.fixed[pica.fixed_at], pica.fix); pica.fixed_at++; }
        break;
    case 0x245: if (v & 1) imm_end(); break;
    case 0x2C0: pica.uni_at = v & 255; pica.uni_n = 0; break;
    case 0x2C1 ... 0x2C8: constant(v); break;
    case 0x2CB: pica.prog_at = v & 4095; break;
    case 0x2CC ... 0x2D3: { uint32_t *p = &pica.prog[pica.prog_at++ & 4095]; if (*p != v) { *p = v; pica.prog_version++; } break; }
    case 0x2D5: pica.swz_at = v & 127; break;
    case 0x2D6 ... 0x2DD: { uint32_t *p = &pica.swz[pica.swz_at++ & 127]; if (*p != v) { *p = v; pica.prog_version++; } break; }
    }
}
// The game goes back and forth between a few programs, several times in every picture. What is known about one is kept under
// its number, so a program that comes back has to get the one it had.
uint32_t pica_program(void) {
    typedef uint32_t U4 __attribute__((vector_size(16), may_alias)); static uint32_t version = ~0u, id, ids, marks[64][3], turn; if (version == pica.prog_version) return id; version = pica.prog_version;
    U4 a = { 1, 2, 3, 4 }, b = { 5, 6, 7, 8 }, c = { 9, 10, 11, 12 }, d = { 13, 14, 15, 16 }; const U4 *w = (const U4 *)pica.prog;
    _Static_assert(__builtin_offsetof(Pica, swz) == __builtin_offsetof(Pica, prog) + 16384, "one after the other");
    for (int i = 0; i < 1024 + 32; i += 4) { __builtin_prefetch(w + i + 32); a = ((a << 5) | (a >> 27)) + w[i]; b = ((b << 5) | (b >> 27)) + w[i + 1]; c = ((c << 5) | (c >> 27)) + w[i + 2]; d = ((d << 5) | (d >> 27)) + w[i + 3]; a ^= b << 13; b += c; c ^= d << 7; d += a; }
    uint32_t t[16] __attribute__((aligned(16))), x = 2166136261u, y = 7; ((U4 *)t)[0] = a; ((U4 *)t)[1] = b; ((U4 *)t)[2] = c; ((U4 *)t)[3] = d; for (int i = 0; i < 16; i++) { x = (x ^ t[i]) * 16777619u; y = ((y << 5) | (y >> 27)) * 9 + t[i]; }
    for (int i = 0; i < 64; i++) if (marks[i][2] && marks[i][0] == x && marks[i][1] == y) return id = marks[i][2];
    uint32_t *m = marks[turn++ & 63]; m[0] = x; m[1] = y; return id = m[2] = ++ids;
}
// Tables, the program and its descriptors come as long runs of words for one register: taken in one go. Returns how many.
static uint32_t run_of(uint32_t id, const uint32_t *w, uint32_t n) {
    if (pica.imm_n || !n) return 0;
    uint32_t *to, at, mask, changed = 0;
    if (id >= 0x2C1 && id <= 0x2C8) {       // constants: the one that was begun, then whole ones
        uint32_t k = 0, each = R[0x2C0] >> 31 ? 4 : 3; while (pica.uni_n && k < n) constant(w[k++]);
        for (; k + each <= n && pica.uni_at < 96; k += each, pica.uni_at++) { uint32_t c = pica.uni_at; pica.own[c >> 5] |= 1u << (c & 31); if (each == 4) four32(pica.cf[c], w + k); else four24(pica.cf[c], w + k); }
        if (k) R[id] = w[k - 1]; return k;
    }
    if (id >= 0x1C8 && id <= 0x1CF) {
        if (pica.light_kind >= 24) return 0;
        to = pica.light[pica.light_kind]; at = pica.light_at; mask = 255; pica.light_at += n;
    } else if (id >= 0x2CC && id <= 0x2D3) { to = pica.prog; at = pica.prog_at; mask = 4095; pica.prog_at += n; }
    else if (id >= 0x2D6 && id <= 0x2DD) { to = pica.swz; at = pica.swz_at; mask = 127; pica.swz_at += n; }
    else return 0;
    for (uint32_t i = 0; i < n; i++) { if (!(i & 31)) __builtin_prefetch(w + i + 96); uint32_t *p = &to[(at + i) & mask], v = w[i]; if (*p != v) { *p = v; changed++; } }
    R[id] = w[n - 1]; if (!changed) return n;
    if (id < 0x200) { pica.light_version += changed; pica.light_dirty |= 1u << pica.light_kind; } else pica.prog_version += changed;
    return n;
}
// The registers where writing one does more than keep the value
static const uint8_t acts[0x300] = { [0x0E6] = 1, [0x0E8 ... 0x0EF] = 1, [0x1C5] = 1, [0x1C8 ... 0x1CF] = 1, [0x22E ... 0x22F] = 1, [0x232 ... 0x235] = 1, [0x23C ... 0x23D] = 1, [0x245] = 1, [0x2C0 ... 0x2C8] = 1, [0x2CB ... 0x2D3] = 1, [0x2D5 ... 0x2DD] = 1 };
void pica_list(const uint32_t *w, uint32_t va, uint32_t bytes) {
    (void)va; uint32_t i = 0, n = bytes / 4; pica_stop = 0;
    for (int jumps = 0; i + 1 < n;) {
        uint32_t v = w[i], h = w[i + 1], id = h & 0xffff, mask = h >> 16 & 15, more = h >> 20 & 0xff, seq = h >> 31; i += 2; __builtin_prefetch(w + i + 64);        // lists come from slow memory: what is a little further on is asked for already
        if (mask == 15 && id < 0x300 && !acts[id] && !pica.imm_n) {
            R[id] = v; if (!more) continue;
            if (seq) { uint32_t k = more < n - i ? more : n - i; if (id + k < 0x300) { uint32_t j = 0; while (j < k && !acts[id + 1 + j]) j++; if (j == k) { for (j = 0; j < k; j++) R[id + 1 + j] = w[i + j]; i += k + (more & 1); continue; } } }
        } else { write(id, v, mask); if (pica_stop) return; }
        int to = id == 0x23C ? 0 : id == 0x23D ? 1 : -1;
        uint32_t k = 0; if (!seq && mask == 15 && more) { k = run_of(id, w + i, more < n - i ? more : n - i); i += k; }
        for (; k < more && i < n && to < 0; k++, i++) { if (seq) id++; write(id, w[i], mask); if (pica_stop) return; to = id == 0x23C ? 0 : id == 0x23D ? 1 : -1; }
        if (more & 1) i++;
        if (to < 0) continue;
        uint32_t at = (R[0x23A + to] & 0x1fffffff) << 3, size = (R[0x238 + to] & 0x1fffff) << 3;
        if (!at || !size || ++jumps > 4096 || !(w = pica_jump(at, size))) break;
        i = 0; n = size / 4; __builtin_prefetch(w); __builtin_prefetch(w + 32);
    }
    imm_end();
}
