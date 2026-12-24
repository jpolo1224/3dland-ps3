// The 3DS's vertex programs run on the processor, for the few draws whose place on the screen has to be known first.
#pragma once
#include <stdint.h>
// What a draw's vertices come to depends on this and nothing else: two draws with the same mark come to the same. The constants
// a program looks at are found while it runs (shade_seen), so that those of other draws do not count. n vertices from the
// lowest one on, or n of those sent by hand: that is the shape. With the constants it looked at (seen) it is the whole mark.
typedef struct { uint32_t a, b; } Mark;
extern uint32_t shade_seen[3];
Mark shade_shape(uint32_t first, uint32_t n, int sent, const uint32_t *ids, uint32_t count);
Mark shade_mark(Mark shape, const uint32_t seen[3]);
void shade_program(void);                                           // before shade_sent; shade_begin does it too
void shade_begin(void);                                             // the draw's layout, from pica.reg
void shade_vertex(uint32_t index, float pos[4], float uv[2]);       // a vertex from memory
void shade_sent(uint32_t i, float pos[4], float uv[2]);             // one sent by hand (pica_imm)
