// fpgame <capture>: what the pixel programs of a kept picture cost: words, instructions and registers, for each draw's program.
#include "cap.h"
#include "fp.h"
#include "pica.h"
uint8_t *g_mem; static FpKey keys[512]; static int uses[512], nk, draws;
static void draw(int kind) { (void)kind; FpKey k; fp_key(&k, pica.reg); draws++; int i = 0; while (i < nk && memcmp(&keys[i], &k, sizeof k)) i++; if (i == nk) { if (nk == 512) return; keys[nk++] = k; } uses[i]++; }
void pica_draw(int i) { draw(i); } void pica_draw_imm(void) { draw(2); }
const uint32_t *pica_jump(uint32_t pa, uint32_t n) { (void)n; return (uint32_t *)(cap_mem + (pa >= 0x20000000 ? pa - 0x20000000 + 0x14000000 : pa - 0x18000000 + 0x1F000000)); }
int main(int argc, char **argv) {
    (void)argc; cap_open(argv[1]); g_mem = cap_mem; double words = 0, ins = 0, regs = 0, cost = 0; int most = 0;
    for (int i = 0; i < ncaps; i++) { Part *p = &caps[i]; if (!strcmp(p->tag, "PICA")) memcpy(&pica, p->w, sizeof pica); if (!strcmp(p->tag, "LIST")) pica_list(p->w, p->arg, p->size); }
    for (int i = 0; i < nk; i++) {
        static FpCode o; fp_build(&o, &keys[i]); int n = 0; for (int j = 0; j < o.n; n++) { int k = 4; for (int a = 1; a < 4; a++) if ((o.w[j + a] >> 16 & 3) == 2) k = 8; j += k; }
        words += o.n * uses[i]; ins += n * uses[i]; regs += o.regs * uses[i]; cost += (double)n * o.regs * uses[i]; if (o.regs > most) most = o.regs;
        if (argc > 2) printf("  %3d draws, light %d: %4d words, %3d instructions, %2d registers\n", uses[i], keys[i].light ? keys[i].n + 1 : 0, o.n, n, o.regs);
    }
    printf("%s: %d draws, %d programs; for each draw %.0f words, %.1f instructions, %.1f registers (most %d), instructions times registers %.0f\n", argv[1], draws, nk, words / draws, ins / draws, regs / draws, most, cost / draws); return 0;
}
