#include "pica.h"
#include <string.h>
Pica pica; float pica_imm[IMM_MAX][12][4];
#define R pica.reg
static inline float bits(uint32_t v) { union { uint32_t u; float f; } x = { v }; return x.f; }
float pica_f24(uint32_t v) {
    v &= 0xffffff; uint32_t s = v >> 23 << 31, e = v >> 16 & 0x7f;
    if (!(v & 0x7fffff)) return bits(s);
    return bits(s | (e == 0x7f ? 0xffu : e + 64) << 23 | (v & 0xffff) << 7);
}
static void four24(float *o, const uint32_t *w) { o[3] = pica_f24(w[0] >> 8); o[2] = pica_f24((w[0] & 0xff) << 16 | w[1] >> 16); o[1] = pica_f24((w[1] & 0xffff) << 8 | w[2] >> 24); o[0] = pica_f24(w[2]); }
static void imm_end(void) { if (pica.imm_n) { pica_draw_imm(); pica.imm_n = 0; } }
static void constant(uint32_t v) {
    pica.uni[pica.uni_n++ & 3] = v; int f32 = R[0x2C0] >> 31; if (pica.uni_n < (f32 ? 4u : 3u)) return;
    if (pica.uni_at < 96) { pica.own[pica.uni_at >> 5] |= 1u << (pica.uni_at & 31); float *o = pica.cf[pica.uni_at]; if (f32) for (int i = 0; i < 4; i++) o[i] = bits(pica.uni[3 - i]); else four24(o, pica.uni); }
    pica.uni_at++; pica.uni_n = 0;
}
static void write(uint32_t id, uint32_t value, uint32_t mask) {
    static const uint32_t m[16] = { 0, 0xff, 0xff00, 0xffff, 0xff0000, 0xff00ff, 0xffff00, 0xffffff, 0xff000000u, 0xff0000ffu, 0xff00ff00u, 0xff00ffffu, 0xffff0000u, 0xffff00ffu, 0xffffff00u, 0xffffffffu };
    if (id >= 0x300) return;
    if (pica.imm_n && (id < 0x232 || id > 0x235)) imm_end();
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
// Tables, the program and its descriptors come as long runs of words for one register: taken in one go. Returns how many.
static uint32_t run_of(uint32_t id, const uint32_t *w, uint32_t n) {
    if (pica.imm_n || !n) return 0;
    uint32_t *to, at, mask, changed = 0;
    if (id >= 0x1C8 && id <= 0x1CF) {
        if (pica.light_kind >= 24) return 0;
        to = pica.light[pica.light_kind]; at = pica.light_at; mask = 255; pica.light_at += n;
    } else if (id >= 0x2CC && id <= 0x2D3) { to = pica.prog; at = pica.prog_at; mask = 4095; pica.prog_at += n; }
    else if (id >= 0x2D6 && id <= 0x2DD) { to = pica.swz; at = pica.swz_at; mask = 127; pica.swz_at += n; }
    else return 0;
    for (uint32_t i = 0; i < n; i++) { uint32_t *p = &to[(at + i) & mask], v = w[i]; if (*p != v) { *p = v; changed++; } }
    R[id] = w[n - 1]; if (!changed) return n;
    if (id < 0x200) { pica.light_version += changed; pica.light_dirty |= 1u << pica.light_kind; } else pica.prog_version += changed;
    return n;
}
void pica_list(const uint32_t *w, uint32_t va, uint32_t bytes) {
    (void)va; uint32_t i = 0, n = bytes / 4;
    for (int jumps = 0; i + 1 < n;) {
        uint32_t v = w[i], h = w[i + 1], id = h & 0xffff, mask = h >> 16 & 15, more = h >> 20 & 0xff, seq = h >> 31; i += 2;
        write(id, v, mask); int to = id == 0x23C ? 0 : id == 0x23D ? 1 : -1;
        uint32_t k = 0; if (!seq && mask == 15 && more) { k = run_of(id, w + i, more < n - i ? more : n - i); i += k; }
        for (; k < more && i < n && to < 0; k++, i++) { if (seq) id++; write(id, w[i], mask); to = id == 0x23C ? 0 : id == 0x23D ? 1 : -1; }
        if (more & 1) i++;
        if (to < 0) continue;
        uint32_t at = (R[0x23A + to] & 0x1fffffff) << 3, size = (R[0x238 + to] & 0x1fffff) << 3;
        if (!at || !size || ++jumps > 4096 || !(w = pica_jump(at, size))) break;
        i = 0; n = size / 4;
    }
    imm_end();
}
