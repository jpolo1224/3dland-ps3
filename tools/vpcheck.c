// vpcheck <capture>...: the vertex programs of kept pictures, converted (ps3/src/vp.c), against 3DNewLand's interpreter on the same vertices.
#include "pica_sw_.c"
#undef swz
#undef prog
#undef cf
#undef light_lut
#undef fog_lut
#include "cap.h"
#include "vp.h"
#include "rsxvp.h"
uint8_t *g_mem; extern uint32_t light_lut[24][256], fog_lut[128];
#include "pica.h"
void ref_state(void) {
    memcpy(pica_regs, pica.reg, sizeof pica.reg); memcpy(pica_vs_prog, pica.prog, sizeof pica.prog); memcpy(pica_vs_prog + 4096, pica.swz, sizeof pica.swz); memcpy(pica_vs_cf, pica.cf, sizeof pica.cf); ref_fixed((void *)pica.fixed);
}
static uint32_t draws, verts, bad, longest; static double worst;
static struct { uint32_t k[24]; VpCode c; } cache[256]; static int nc;
static void draw(int kind) {
    ref_state(); draws++; uint32_t key[24] = { pica.reg[0x2BA] & 0xffff, pica.reg[0x2B0], pica.reg[0x4F], pica.reg[0x2BD], pica.prog_version }; memcpy(key + 5, &pica.reg[0x2B1], 16); memcpy(key + 9, &pica.reg[0x50], 28);
    int i = 0; while (i < nc && memcmp(cache[i].k, key, sizeof key)) i++;
    if (i == nc) { nc++; memcpy(cache[i].k, key, sizeof key); if (!vp_build(&cache[i].c, pica.prog, pica.swz, pica.reg, 31, 0)) printf("NOT CONVERTED: entry %x: %s\n", key[0], cache[i].c.why); if (cache[i].c.n > (int)longest) longest = cache[i].c.n; }
    VpCode *v = &cache[i].c; if (v->why) { bad++; return; }
    static float c[VPC_COUNT][4]; memset(c, 0, sizeof c); memcpy(c, pica.cf, sizeof pica.cf); c[VPC_K][1] = 1; c[VPC_K][2] = .5f; c[VPC_K][3] = -1; for (int r = 0; r < 4; r++) c[VPC_FIX + r][r] = 1;
    uint32_t n = pica.reg[0x228], ix = pica.reg[0x227]; if (kind == 2) n = 0; if (n > 600) n = 600;
    for (uint32_t j = 0; j < n; j++) {
        uint32_t p = vtx_va(ix & 0x7fffffff) + (ix >> 31 ? 2 * j : j), id = kind ? ix >> 31 ? rd16(p) : rd8(p) : j + pica.reg[0x22A];
        Vtx a = shade_vertex(id); VS s; memset(&s, 0, sizeof s); load_vertex(id, &s); RVp r; memset(&r, 0, sizeof r); memcpy(r.in, s.in, sizeof r.in); r.c = c;
        if (!rvp_run(&r, v->w, v->n)) { printf("does not run\n"); bad++; return; }
        float want[22] = { a.pos.x, a.pos.y, a.pos.z, a.pos.w, a.col.x, a.col.y, a.col.z, a.col.w, a.uv[0][0], a.uv[0][1], a.uv[1][0], a.uv[1][1], a.uv[2][0], a.uv[2][1], a.tw, a.quat.x, a.quat.y, a.quat.z, a.quat.w, a.view[0], a.view[1], a.view[2] };
        static const uint8_t o[22] = { 0,1,2,3, 4,5,6,7, 28,29,30,31, 32,33,34, 36,37,38,39, 40,41,42 }; int off = 0; verts++;
        for (int q = 0; q < 22; q++) { float g = r.out[o[q] / 4][o[q] % 4]; if (!memcmp(&g, &want[q], 4) || g == want[q] || (g != g && want[q] != want[q])) continue; double e = fabs(g - want[q]) / fmax(1, fabs(want[q])); if (e > worst) worst = e; if (!(e < 1e-5)) { if (bad < 5 && !off) printf("entry %x vertex %u value %d: %g, not %g\n", key[0], id, q, g, want[q]); off = 1; } }
        bad += off;
    }
}
void pica_draw(int i) { draw(i); } void pica_draw_imm(void) { draw(2); }
const uint32_t *pica_jump(uint32_t pa, uint32_t n) { return (uint32_t *)(cap_mem + (pa >= 0x20000000 ? pa - 0x20000000 + 0x14000000 : pa - 0x18000000 + 0x1F000000)); }
int main(int argc, char **argv) {
    cap_open(argv[1]); g_mem = cap_mem;
    for (int i = 0; i < ncaps; i++) { Part *p = &caps[i]; if (!strcmp(p->tag, "PICA")) memcpy(&pica, p->w, sizeof pica); if (!strcmp(p->tag, "LIST")) pica_list(p->w, p->arg, p->size); }
    printf("%s: %u draws, %u vertices, %d programs (longest %u), %u wrong, largest difference %g\n", argv[1], draws, verts, nc, longest, bad, worst); return bad != 0;
}
