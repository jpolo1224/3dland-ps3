// One picture on the television instead of the 3DS's two screens: where each draw goes, and what the touch screen shows.
#pragma once
#include <stdint.h>
enum { SCREEN_NONE, SCREEN_HUD, SCREEN_MENU };                      // the touch screen's part in the picture
enum { HUD_ITEM, HUD_NAME, HUD_MEDALS, HUD_LIVES, HUD_PIECES };
typedef struct { int kind, course, map, menu, item; float box[HUD_PIECES][4]; } Touch;    // a frame of it; boxes x0 x1 y0 y1, x1 <= x0: none
typedef struct { unsigned n, range, dim; float w0, w1; int front; } ShadeMost; extern ShadeMost shade_most;      // for the log: the flat draw that took most to work out
extern int single, map_open, hud_on /* the course's pieces are on the television */; extern Touch touch;                    // set by the player, by input.c, by touch_end
// a draw of 3D's screen (count vertices, ids 0: in a row from first): 0 left out; fix: the rows that place it (RSX x, y from the 3DS's clip space)
int top_draw(const uint32_t *ids, uint32_t first, uint32_t count, int sent, float fix[2][4]);
void touch_begin(void);                                             // its first draw comes
int touch_draw(const uint32_t *ids, uint32_t first, uint32_t count, int sent, int *restart);   // 0 left out; restart: what is there goes first
void touch_end(void);                                               // its frame is whole
int hud_seen(void);                                                 // the course's time is on the upper screen
int top_still(void);                                                // the last one keeps the game's own pace (the circle that closes on Mario)
