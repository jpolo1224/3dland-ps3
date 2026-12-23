// order <capture>: the first picture's draws in order, with the state that decides what they cover.
#include "cap.h"
#include "pica.h"
#define R pica.reg
static int nd;
static void draw(int k) {
    if (++nd > 170) return;
    printf("%3d n%-5u cull%u zs%05x st%08x/%03x bl%08x/%x acc%x%x%x%x fp:l%u f%u tex%x const%08x tev0 %08x %08x %08x %08x at%x\n", nd, k == 2 ? pica.imm_n : R[0x228], R[0x40] & 3, R[0x107], R[0x105], R[0x106], R[0x101], (R[0x100] >> 4 & 0xf0) | (R[0x102] & 15), R[0x112] & 15, R[0x113] & 15, R[0x114] & 3, R[0x115] & 3,
        R[0x8F] & 1, R[0xE0] & 7, R[0x80] & 7, R[0x103], R[0xC0], R[0xC1], R[0xC2], R[0xC3], R[0x104]);
}
void pica_draw(int i) { draw(i); } void pica_draw_imm(void) { draw(2); }
const uint32_t *pica_jump(uint32_t pa, uint32_t n) { return (uint32_t *)(cap_mem + (pa >= 0x20000000 ? pa - 0x20000000 + 0x14000000 : pa - 0x18000000 + 0x1F000000)); }
int main(int argc, char **argv) {
    cap_open(argv[1]);
    for (int i = 0; i < ncaps; i++) { Part *p = &caps[i]; if (!strcmp(p->tag, "PICA")) memcpy(&pica, p->w, sizeof pica); if (!strcmp(p->tag, "LIST")) pica_list(p->w, p->arg, p->size); }
}
