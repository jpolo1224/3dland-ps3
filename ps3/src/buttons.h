// The touch screen's things on the controller's buttons (buttons.c), and what the graphics side tells it.
#pragma once
#include <stdint.h>
void buttons_seen_begin(void); void buttons_seen(uint32_t key, const float box[4]); void buttons_seen_end(void);    // the touch screen's draws: x0 x1 y0 y1, in its dots
int buttons_marks_hidden(void);                                 // the game's own marks, while another thing is chosen
int buttons_mark(float box[4]);                                 // 1: a box round something, 2: a ring; 0: nothing chosen
int buttons_touch(uint32_t *buttons, int camera, int *x, int *y);   // the game's buttons go through here; 1: it is touched at x, y. camera: -1 left, 1 right. 2: the stick is taken
int buttons_second(void);                                       // a second controller is there
int input_second(uint32_t *buttons, int *x, int *y);
void rumble_lens(float down, float across); void rumble_death(int life_taken);
