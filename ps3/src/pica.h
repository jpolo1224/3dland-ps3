// The 3DS's graphics chip (PICA200) as its command lists leave it: registers, vertex program, constants and tables.
// The same on the PS3 and in the tools on the Mac. After 3DNewLand's native/runtime/pica.c and pica_sw.c (GPL-2.0-or-later
// and GPL-3.0-or-later).
#pragma once
#include <stdint.h>
typedef struct {
    uint32_t reg[0x300] __attribute__((aligned(16)));
    uint32_t prog[4096], swz[128];      // the vertex program and its operand descriptors
    float cf[96][4] __attribute__((aligned(16)));                    // its constants, x y z w
    float fixed[16][4];                 // attributes that are the same for a whole draw
    uint32_t light[24][256], fog[128];  // tables: 0-6 D0 D1 - FR RB RG RR, 8-15 spot, 16-23 distance
    uint32_t prog_at, swz_at, uni_at, uni_n, uni[4], fixed_at, fixed_n, fix[3], light_at, light_kind, fog_at, imm_attr, imm_n;
    uint32_t prog_version, light_version, fog_version, light_dirty;
    uint32_t own[3];                    // constants set since whoever listens cleared this
} Pica;
#define IMM_MAX 512
extern Pica pica; extern float pica_imm[IMM_MAX][12][4];
void pica_list(const uint32_t *w, uint32_t va, uint32_t bytes);
extern int pica_stop;                   // set by whoever listens: the rest of the list is not wanted
uint32_t pica_program(void);            // which vertex program that is: the same one has the same number whenever it comes back
// what a list asks for; written by whoever listens
void pica_draw(int indexed);            // reg holds everything (0x228 the count)
void pica_draw_imm(void);               // imm_n vertices, sent by hand
const uint32_t *pica_jump(uint32_t va, uint32_t bytes);     // a list goes on elsewhere: its words
float pica_f24(uint32_t v);
