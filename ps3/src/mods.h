// What is changed in the game while it runs (mods.c): the camera for a wide screen, the cheats, two players.
#pragma once
#include "g3.h"
extern volatile int game_ends;                  // 1: quit, 2: start again
void mods_start(void);                          // the program is in memory
int mods_hook(Cpu *c, int thread, u32 pc);      // before the instruction there; 1: the function it begins has been answered (r0)
void mods_map(void);                            // a world map is there: no course is
int mods_playing(void);                         // a course with two players
int mods_bubble(int p, const char **name);      // 0: he is not in one, 1: he is, 2: he can come out
