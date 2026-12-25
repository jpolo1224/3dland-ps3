// The screen, the command buffer and graphics memory (rsx.c). Only the graphics thread uses these.
#pragma once
#include <stdint.h>
extern uint32_t *rsx_at, rsx_w, rsx_h, rsx_turn, rsx_pitch;    // where the next command goes; the screen's size; changes when the ring starts over
int rsx_open(void);
void rsx_room(void);                                // room for 8192 words
void rsx_submit(void); void rsx_finish(void);
void rsx_target(uint32_t colour, uint32_t pitch, uint32_t depth, uint32_t depth_pitch, uint32_t w, uint32_t h, int samples /* 1, 2, 4 */);
uint32_t rsx_back(void); void rsx_show(void); int rsx_flipping(void);
extern uint64_t rsx_waited, rsx_flip_waited;          // for the RSX to be done, for the screen (k_tb)
int rsx_mode(uint32_t lines);                       // 720 or 1080, where the television takes it; 0: as it was
void rsx_next(void);                                // a new frame: the other half of the ring, once the chip is done with it
int rsx_fits(uint32_t bytes);                       // without starting the ring over
void rsx_aside(uint32_t *to); uint32_t *rsx_aside_end(void);    // commands go to memory instead; where they ended
void *rsx_alloc(uint32_t bytes, uint32_t *offset); void rsx_free(void *p);
uint32_t rsx_tiled_pitch(uint32_t pitch); void *rsx_alloc_tiled(uint32_t pitch, uint32_t rows, int depth, uint32_t *offset);
void rsx_reserve(uint32_t bytes); void *rsx_ring(uint32_t bytes, uint32_t *offset);     // reserve first, once for each draw
// Room for a program that is kept, for as long as rsx_program_kept says so. 0: none just now, the ring has to do
typedef struct { uint32_t offset, block, turn; } Place;
void *rsx_program(uint32_t bytes, Place *place); int rsx_program_kept(const Place *place); extern uint32_t rsx_programs;
static inline void rsx_cmd(uint32_t reg, uint32_t words) { *rsx_at++ = words << 18 | reg; }
static inline void rsx_word(uint32_t v) { *rsx_at++ = v; }
static inline void rsx_reg(uint32_t reg, uint32_t v) { rsx_cmd(reg, 1); rsx_word(v); }
