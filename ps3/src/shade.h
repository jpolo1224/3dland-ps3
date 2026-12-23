// The 3DS's vertex programs run on the processor, for the few draws whose place on the screen has to be known first.
#pragma once
#include <stdint.h>
void shade_begin(void);                                             // the draw's layout, from pica.reg
void shade_vertex(uint32_t index, float pos[4], float uv[2]);       // a vertex from memory
void shade_sent(uint32_t i, float pos[4], float uv[2]);             // one sent by hand (pica_imm)
