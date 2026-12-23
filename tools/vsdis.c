// vsdis <capture>: the vertex programs a kept picture runs, as the instructions reachable from each entry point.
#include "cap.h"
#include "pica.h"
static uint8_t hit[4096]; static uint32_t entries[64]; static int ne; static int ops[64], total;
static void walk(uint32_t pc, uint32_t end) {
    while (pc < end && pc < 4096) {
        uint32_t i = pica.prog[pc], op = i >> 26, dst = i >> 10 & 0xfff, num = i & 0xff;
        if (hit[pc]) return;
        hit[pc] = 1; total++; ops[op >= 0x38 ? 0x38 : op >= 0x30 ? 0x30 : op]++;
        if (op == 0x22) return;
        if (op >= 0x24 && op <= 0x26) walk(dst, dst + num);
        if (op == 0x27 || op == 0x28) walk(dst, dst + num);
        if (op == 0x2c || op == 0x2d) walk(dst, 4096);
        pc++;
    }
}
static void draw(void) {
    uint32_t e = pica.reg[0x2BA] & 0xffff; for (int k = 0; k < ne; k++) if (entries[k] == e) return;
    entries[ne++] = e; memset(hit, 0, sizeof hit); memset(ops, 0, sizeof ops); total = 0; walk(e, 4096);
    printf("entry %x: %d instructions; bools %x, loops %x %x %x %x;", e, total, pica.reg[0x2B0] & 0xffff, pica.reg[0x2B1], pica.reg[0x2B2], pica.reg[0x2B3], pica.reg[0x2B4]);
    for (int k = 0; k < 64; k++) if (ops[k]) printf(" %02x:%d", k, ops[k]);
    printf("\n");
}
void pica_draw(int i) { draw(); } void pica_draw_imm(void) { draw(); }
const uint32_t *pica_jump(uint32_t pa, uint32_t n) { return (uint32_t *)(cap_mem + (pa >= 0x20000000 ? pa - 0x20000000 + 0x14000000 : pa - 0x18000000 + 0x1F000000)); }
int main(int argc, char **argv) {
    cap_open(argv[1]);
    for (int i = 0; i < ncaps; i++) { Part *p = &caps[i]; if (!strcmp(p->tag, "PICA")) memcpy(&pica, p->w, sizeof pica); if (!strcmp(p->tag, "LIST")) pica_list(p->w, p->arg, p->size); }
    return 0;
}
