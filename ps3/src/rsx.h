// The screen, the command buffer and graphics memory (rsx.c). Only the graphics thread uses these.
#pragma once
#include <stdint.h>
extern uint32_t *rsx_at, rsx_w, rsx_h, rsx_turn;    // where the next command goes; the screen's size; changes when the ring starts over
int rsx_open(void);
void rsx_room(void);                                // room for 8192 words
void rsx_submit(void); void rsx_finish(void);
void rsx_target(uint32_t colour, uint32_t pitch, uint32_t depth, uint32_t depth_pitch, uint32_t w, uint32_t h);
uint32_t rsx_back(void); void rsx_show(void);
void *rsx_alloc(uint32_t bytes, uint32_t *offset); void rsx_free(void *p);
void rsx_reserve(uint32_t bytes); void *rsx_ring(uint32_t bytes, uint32_t *offset);     // reserve first, once for each draw
static inline void rsx_cmd(uint32_t reg, uint32_t words) { *rsx_at++ = words << 18 | reg; }
static inline void rsx_word(uint32_t v) { *rsx_at++ = v; }
static inline void rsx_reg(uint32_t reg, uint32_t v) { rsx_cmd(reg, 1); rsx_word(v); }
