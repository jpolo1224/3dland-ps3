// The pictures between two of the game's frames: its draws again, each one's constants half way from those it had before.
#pragma once
#include <stdint.h>
enum { INTERP_MOST = 512 };
typedef struct {
    uint32_t key[6];            // program, vertices, indices, count, texture, target
    uint32_t own[3], hash;
    uint8_t depth, writes, stencil, still /* drawn as it is */, has_change, placed, cam_row, cam_here, cam_second; int alike, nth, match, part0, parts;
    uint8_t nruns, run[48][2];  // which constants are not as they were: from, to
    uint8_t went[96];           // the same, one by one: only those have something in `change`
    float cf[96][4] __attribute__((aligned(16))), change[96][4];
} IDraw;
int interp_open(void);                  // 0: no memory
void interp_start(void);                // a frame begins
IDraw *interp_new(void);                // its next draw, to be filled in; 0: too many
void interp_undo(void);                 // not that one after all
int interp_match(void);                 // it is whole; 0: there is none before it
void interp_middle(int i, float cf[96][4]);
void interp_forget(void);               // the next frame does not go on from this one
