// What the player can set (settings.c keeps it, menu.c shows it).
#pragma once
enum { S_VOLUME, S_TWO_SCREENS, S_LINES, S_FPS60, S_SHAPE, S_AA, S_BRIGHT, S_CONTRAST, S_COLOUR, S_ZOOM, S_FOG, S_SHOW_FPS,
       S_HUD_ITEM, S_HUD_NAME, S_HUD_MEDALS, S_HUD_LIVES, S_HUD_SIZE, S_MENU_SIZE, S_DIM,
       S_STICK, S_STICK_TURNED, S_DEAD, S_RUMBLE, S_RUMBLE_SIZE, S_CROSS, S_CIRCLE, S_SQUARE, S_TRIANGLE, S_L1, S_R1, S_L2, S_R2,
       S_INVINCIBLE, S_LIVES, S_TIMER, S_HD, S_COOP, S_COUNT };
typedef struct { const char *key, *name; short low, high, step, standard; const char *const *names; } Setting;   // names: one for each value
extern const Setting settings[S_COUNT];
extern int set[S_COUNT];
void settings_load(void); void settings_save(void); void settings_standard(int from, int to);
