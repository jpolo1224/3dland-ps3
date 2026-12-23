// The options (Select + Start), and what little is written over the game. Places are of a screen of 1280 x 720.
#pragma once
#include <stdint.h>
enum { MENU_TEXTURE = 512, MENU_PIECES = 1600 };
typedef struct { float x0, y0, x1, y1, u0, v0, u1, v1; uint32_t colour; } MenuPiece;
extern MenuPiece menu_pieces[MENU_PIECES]; extern volatile int menu_open;
void menu_texture(uint32_t *to);                                // its letters, for the RSX
int menu_paint(int *n);                                         // by the graphics thread, for each picture
enum { M_UP = 1, M_DOWN = 2, M_LEFT = 4, M_RIGHT = 8, M_OK = 16, M_BACK = 32, M_PREV = 64, M_NEXT = 128, M_OPEN = 256 };
void menu_input(uint32_t held);                                 // 60 times a second, by the main thread
void menu_second(void);                                         // once a second
