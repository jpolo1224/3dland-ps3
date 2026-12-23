// stats <capture>...: what the draws of kept pictures use, for the work on the renderer.
#include "cap.h"
#include "pica.h"
static int cur_list, nd; static uint32_t seen[4096][8]; static int count[4096], ns; static const char *what[4096];
static void note(const char *k, uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f) { uint32_t v[8] = { (uint32_t)(uintptr_t)k, a, b, c, d, e, f, 0 }; for (int i = 0; i < ns; i++) if (!memcmp(seen[i], v, 32)) { count[i]++; return; } if (ns < 4096) { memcpy(seen[ns], v, 32); what[ns] = k; count[ns++] = 1; } }
static uint32_t H(const uint32_t *w, int n) { uint32_t h = 2166136261u; while (n--) h = (h ^ *w++) * 16777619u; return h; }
#define R pica.reg
static void draw(int kind) {
    nd++; note("draws: kind, prim, geometry", kind, R[0x25E] >> 8 & 3, R[0x229] & 3, 0, 0, 0);
    uint32_t mix[34]; memcpy(mix, &R[0x2BA], 4); 
    note("vertex program: hash, entry, outputs, bools", H(pica.prog, 4096) ^ H(pica.swz, 128), R[0x2BA] & 0xffff, R[0x4F], H(&R[0x50], 7), R[0x2B0] & 0xffff, H(&R[0x2B1], 4));
    uint32_t t[37], n = 0; static const uint16_t s[6] = { 0xC0, 0xC8, 0xD0, 0xD8, 0xF0, 0xF8 }; for (int i = 0; i < 6; i++) { t[n++] = R[s[i]]; t[n++] = R[s[i] + 1]; t[n++] = R[s[i] + 2]; t[n++] = R[s[i] + 4]; } t[n++] = R[0xE0] & 0xff00; t[n++] = R[0x80] & 0x2407; t[n++] = R[0x8F] & 1;
    note("combiners: hash, textures, light, fog", H(t, n), R[0x80] & 0x2407, R[0x8F] & 1, R[0xE0] & 7, 0, 0);
    if (R[0x8F] & 1) note("light: 1c3 1c4 1c2 1d9 1d0 1d1", R[0x1C3], R[0x1C4], R[0x1C2], R[0x1D9], R[0x1D0], R[0x1D1]);
    note("blend: 100 101 102", R[0x100], R[0x100] >> 8 & 1 ? R[0x101] : 0, R[0x102], 0, 0, 0); note("tests: alpha 104, stencil 105 106, depth 107, cull", R[0x104] & 0x71, R[0x105] & 0xffffff01, R[0x106], R[0x107], R[0x40] & 3, 0);
    note("target: colour, depth, size, formats", R[0x11D], R[0x11C], R[0x11E], R[0x117] , R[0x116], 0); note("depth map: 4d 4e 6d", R[0x4D], R[0x4E], R[0x6D], 0, 0, 0); note("access: 112-115", R[0x112], R[0x113], R[0x114], R[0x115], 0, 0);
    static const uint16_t tx[3] = { 0x81, 0x91, 0x99 }, fm[3] = { 0x8E, 0x96, 0x9E }; for (int u = 0; u < 3; u++) if (R[0x80] >> u & 1) { note("texture: unit, format, param, size, lod", u, R[fm[u]] & 15, R[tx[u] + 2], R[tx[u] + 1], R[tx[u] + 3], 0); }
    note("scissor", R[0x65], R[0x66], R[0x67], 0, 0, 0); note("viewport", R[0x41], R[0x43], R[0x68], 0, 0, 0);
    note("attributes: 201 202, buffers", R[0x201], R[0x202], R[0x203 + 1], R[0x205], R[0x2BB], R[0x2BC]);
}
void pica_draw(int i) { draw(i); } void pica_draw_imm(void) { draw(2); }
const uint32_t *pica_jump(uint32_t pa, uint32_t n) { return (uint32_t *)(cap_mem + (pa >= 0x20000000 ? pa - 0x20000000 + 0x14000000 : pa - 0x18000000 + 0x1F000000)); }
int main(int argc, char **argv) {
    const char *only = argc > 2 ? argv[2] : ""; cap_open(argv[1]);
    for (int i = 0; i < ncaps; i++) { Part *p = &caps[i]; if (!strcmp(p->tag, "PICA")) memcpy(&pica, p->w, sizeof pica); if (!strcmp(p->tag, "CMD ")) { if ((p->w[0] & 0xff) != 1) printf("gx %x %08x %08x %08x %08x %08x\n", p->w[0], p->w[1], p->w[2], p->w[3], p->w[4], p->w[5]); } if (!strcmp(p->tag, "LIST")) { int a = nd; pica_list(p->w, p->arg, p->size); printf("list %08x %u bytes, %d draws\n", p->arg, p->size, nd - a); } }
    const char *last = 0; for (int k = 0; k < ns; k++) { int first = 1; for (int j = 0; j < k; j++) if (what[j] == what[k]) first = 0; if (!first || !strstr(what[k], only)) continue; printf("%s\n", what[k]); for (int j = k; j < ns; j++) if (what[j] == what[k]) printf("  %4d x %x %x %x %x %x %x\n", count[j], seen[j][1], seen[j][2], seen[j][3], seen[j][4], seen[j][5], seen[j][6]); }
    return 0;
}
