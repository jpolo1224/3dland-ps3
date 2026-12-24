// fpgame <capture>: what the pixel programs of a kept picture cost: words, instructions and registers, for each draw's program.
#include "cap.h"
#include "fp.h"
#include "pica.h"
uint8_t *g_mem; static FpKey keys[512]; static int uses[512], nk, draws;
static void draw(int kind) { (void)kind; FpKey k; fp_key(&k, pica.reg); draws++; int i = 0; while (i < nk && memcmp(&keys[i], &k, sizeof k)) i++; if (i == nk) { if (nk == 512) return; keys[nk++] = k; } uses[i]++; }
void pica_draw(int i) { draw(i); } void pica_draw_imm(void) { draw(2); }
const uint32_t *pica_jump(uint32_t pa, uint32_t n) { (void)n; return (uint32_t *)(cap_mem + (pa >= 0x20000000 ? pa - 0x20000000 + 0x14000000 : pa - 0x18000000 + 0x1F000000)); }
static uint32_t h2(uint32_t v) { return v << 16 | v >> 16; }
static void show(const FpCode *o) {
    static const char *n[64] = { [1] = "MOV", "MUL", "ADD", "MAD", "DP3", "DP4", [8] = "MIN", "MAX", "SLT", "SGE", "SLE", "SGT", "SNE", "SEQ", "FRC", "FLR", "KIL", [0x17] = "TEX", [0x1A] = "RCP", "RSQ", [0x1D] = "LG2" };
    for (int j = 0; j < o->n;) {
        uint32_t d[4]; for (int a = 0; a < 4; a++) d[a] = h2(o->w[j + a]); int op = d[0] >> 24 & 63, k = 4, q = op == 4 ? 3 : op == 18 ? 0 : op == 1 || op >= 16 ? 1 : 2; printf("      %s%s r%d.", n[op] ? n[op] : "?", d[0] >> 31 ? "_sat" : "", d[0] >> 1 & 63); for (int c = 0; c < 4; c++) if (d[0] >> (9 + c) & 1) putchar("xyzw"[c]); if (d[0] >> 30 & 1) printf(" cc"); if (op == 0x17) printf(" t%d", d[0] >> 17 & 15); if (d[2] >> 28 & 7) printf(" *%d", d[2] >> 28 & 7);
        for (int a = 1; a < 4; a++) if ((d[a] & 3) == 2) k = 8;
        for (int a = 1; a <= q; a++) { printf(", %s%s", d[a] >> 17 & 1 ? "-" : "", (a == 1 ? d[1] >> 29 & 1 : d[a] >> 18 & 1) ? "|" : ""); if ((d[a] & 3) == 0) printf("r%d", d[a] >> 2 & 63); else if ((d[a] & 3) == 1) printf("in%d", d[0] >> 13 & 15); else { int id = -1; for (int p = 0; p < o->patches; p++) if (o->patch[p].word == j + 4) id = o->patch[p].id; if (id >= 0) printf("n%d", id); else { union { uint32_t u; float f; } v[4]; for (int c = 0; c < 4; c++) v[c].u = h2(o->w[j + 4 + c]); printf("(%g %g %g %g)", v[0].f, v[1].f, v[2].f, v[3].f); } } putchar('.'); for (int c = 0; c < 4; c++) putchar("xyzw"[d[a] >> (9 + 2 * c) & 3]); }
        putchar('\n'); j += k;
    }
}
int main(int argc, char **argv) {
    (void)argc; cap_open(argv[1]); g_mem = cap_mem; double words = 0, ins = 0, regs = 0, cost = 0; int most = 0;
    for (int i = 0; i < ncaps; i++) { Part *p = &caps[i]; if (!strcmp(p->tag, "PICA")) memcpy(&pica, p->w, sizeof pica); if (!strcmp(p->tag, "LIST")) pica_list(p->w, p->arg, p->size); }
    for (int i = 0; i < nk; i++) {
        static FpCode o; fp_build(&o, &keys[i]); int n = 0; for (int j = 0; j < o.n; n++) { int k = 4; for (int a = 1; a < 4; a++) if ((o.w[j + a] >> 16 & 3) == 2) k = 8; j += k; }
        words += o.n * uses[i]; ins += n * uses[i]; regs += o.regs * uses[i]; cost += (double)n * o.regs * uses[i]; if (o.regs > most) most = o.regs;
        if (argc > 2) printf("  %3d draws, light %d: %4d words, %3d instructions, %2d registers\n", uses[i], keys[i].light ? keys[i].n + 1 : 0, o.n, n, o.regs);
        if (argc > 3 && uses[i] >= atoi(argv[3])) show(&o);
    }
    printf("%s: %d draws, %d programs; for each draw %.0f words, %.1f instructions, %.1f registers (most %d), instructions times registers %.0f\n", argv[1], draws, nk, words / draws, ins / draws, regs / draws, most, cost / draws); return 0;
}
