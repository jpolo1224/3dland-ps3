// ref <capture> <folder>: the picture as 3DNewLand's software renderer draws it, to compare ours with.
#include "gpu.h"
#include "cap.h"
#include "pica_int.h"
uint8_t *g_mem;
#include "gsp.inc"
extern uint32_t light_lut[24][256], fog_lut[128];
typedef struct { uint32_t reg[0x300], prog[4096], swz[128]; float cf[96][4], fixed[16][4]; uint32_t light[24][256], fog[128], prog_at, swz_at, uni_at, uni_n, uni[4], fixed_at, fixed_n, fix[3], light_at, light_kind, fog_at; } Saved;
void pica_sw_write(uint32_t, uint32_t); void ref_fixed(const float (*)[4]);
static void state(const Saved *s) {
    memcpy(pica_regs, s->reg, sizeof s->reg); memcpy(pica_vs_prog, s->prog, 4096 * 4); memcpy(pica_vs_prog + 4096, s->swz, 512); memcpy(pica_vs_cf, s->cf, sizeof s->cf); memcpy(light_lut, s->light, sizeof s->light); memcpy(fog_lut, s->fog, 512); pica_vs_version++;
    ref_fixed(s->fixed); pica_sw_write(0x2CB, s->prog_at); pica_sw_write(0x2D5, s->swz_at); pica_sw_write(0x2C0, s->reg[0x2C0]); pica_sw_write(0x1C5, s->light_kind << 8 | s->light_at); pica_sw_write(0x0E6, s->fog_at);
}
static void picture(const char *dir, int n, uint32_t a, uint32_t w, uint32_t h, int fmt) {   // 240 wide, on its side
    uint8_t *o = malloc(w * h * 3); int bp = bpp_of[fmt]; for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) { uint8_t c[4]; decode_px(g_mem + a + (y * w + x) * bp, fmt, c); memcpy(o + ((w - 1 - x) * h + y) * 3, c, 3); }
    char p[300]; snprintf(p, sizeof p, "%s/ref%02d_%08x.ppm", dir, n, a); cap_png(p, o, h, w); free(o); printf("%s\n", p);
}
int main(int argc, char **argv) {
    cap_open(argv[1]); g_mem = cap_mem; int n = 0;
    for (int i = 0; i < ncaps; i++) {
        Part *p = &caps[i]; uint32_t *w = p->w;
        if (!strcmp(p->tag, "PICA")) state((Saved *)w);
        if (!strcmp(p->tag, "JUMP")) memcpy(g_mem + p->arg, w, p->size);
        if (strcmp(p->tag, "CMD ")) continue;
        switch (w[0] & 0xff) {
        case 1: { Part *l = p + 1; for (Part *q = l + 1; q < caps + ncaps && !strcmp(q->tag, "JUMP"); q++) memcpy(g_mem + q->arg, q->w, q->size); pica_run_buf((uint8_t *)l->w, l->arg, l->size); break; }
        case 2: for (int k = 0; k < 2; k++) { uint32_t a = w[1 + 3 * k], v = w[2 + 3 * k], e = w[3 + 3 * k], c = w[7] >> 16 * k & 0xffff, b = (c >> 8 & 3) == 0 ? 2 : (c >> 8 & 3) == 1 ? 3 : 4; for (; a && a + b <= e; a += b) memcpy(g_mem + a, &v, b); } break;
        case 3: display_transfer(w[1], w[2], w[3], w[4], w[5]); if (!(w[5] & 2) && (w[4] & 0xffff) == 240) picture(argv[2], n++, w[2], w[4] & 0xffff, w[4] >> 16, w[5] >> 12 & 7); break;
        case 4: texture_copy(w[1], w[2], w[3], w[4], w[5]); break;
        }
    }
    return 0;
}
