// shadecheck <capture>...: ps3/src/shade.c's places and coordinates against 3DNewLand's interpreter, on every draw of kept pictures.
#define shade_vertex shade_vertex_ref
#include "pica_sw_.c"
#undef shade_vertex
#undef swz
#undef prog
#undef cf
#undef light_lut
#undef fog_lut
#include "cap.h"
#include "shade.h"
#include "pica.h"
uint8_t *g_mem; static uint32_t draws, verts, bad; static double worst;
static void draw(int kind) {
    if (kind == 2) { draws++; return; }
    memcpy(pica_regs, pica.reg, sizeof pica.reg); memcpy(pica_vs_prog, pica.prog, sizeof pica.prog); memcpy(pica_vs_prog + 4096, pica.swz, sizeof pica.swz); memcpy(pica_vs_cf, pica.cf, sizeof pica.cf); memcpy(fixed_attr, pica.fixed, sizeof pica.fixed);
    draws++; shade_begin(); uint32_t n = pica.reg[0x228], ix = pica.reg[0x227]; if (n > 400) n = 400;
    for (uint32_t j = 0; j < n; j++) {
        uint32_t p = vtx_va(ix & 0x7fffffff) + (ix >> 31 ? 2 * j : j), id = kind ? ix >> 31 ? rd16(p) : rd8(p) : j + pica.reg[0x22A];
        Vtx a = shade_vertex_ref(id); float g[4], uv[2], w[6] = { a.pos.x, a.pos.y, a.pos.z, a.pos.w, a.uv[0][0], a.uv[0][1] }; shade_vertex(id, g, uv); verts++; int off = 0;
        for (int k = 0; k < 6; k++) { float v = k < 4 ? g[k] : uv[k - 4]; if (v == w[k] || (v != v && w[k] != w[k])) continue; double e = fabs(v - w[k]) / fmax(1, fabs(w[k])); if (e > worst) worst = e; if (!(e < 1e-5)) off = 1; }
        bad += off;
    }
}
void pica_draw(int i) { draw(i); } void pica_draw_imm(void) { draw(2); }
const uint32_t *pica_jump(uint32_t pa, uint32_t n) { return (uint32_t *)(cap_mem + (pa >= 0x20000000 ? pa - 0x20000000 + 0x14000000 : pa - 0x18000000 + 0x1F000000)); }
int main(int argc, char **argv) {
    cap_open(argv[1]); g_mem = cap_mem;
    for (int i = 0; i < ncaps; i++) { Part *p = &caps[i]; if (!strcmp(p->tag, "PICA")) memcpy(&pica, p->w, sizeof pica); if (!strcmp(p->tag, "LIST")) pica_list(p->w, p->arg, p->size); }
    printf("%s: %u draws, %u vertices, %u wrong, largest difference %g\n", argv[1], draws, verts, bad, worst); return bad != 0;
}
