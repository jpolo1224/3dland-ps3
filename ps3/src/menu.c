#include "g3.h"
#include "menu.h"
#include "settings.h"
#include "single.h"
#include "font.h"
#include "mods.h"
#include "buttons.h"
#include "hd.h"
#include <stdio.h>
MenuPiece menu_pieces[MENU_PIECES]; volatile int menu_open; static int np;
void menu_texture(u32 *to) {
    u32 *e = to + MENU_TEXTURE * MENU_TEXTURE; for (u32 i = 0; i < sizeof font_runs; i++) for (int n = font_runs[i] >> 4; n >= 0 && to < e; n--) *to++ = (font_runs[i] & 15) * 17u << 24 | 0xffffff; while (to < e) *to++ = 0xffffff;
}
static void put(float x, float y, float w, float h, float u, float v, float uw, float vh, u32 c) { if (np < MENU_PIECES) menu_pieces[np++] = (MenuPiece){ x, y, x + w, y + h, u, v, u + uw, v + vh, c }; }
static void box(float x, float y, float w, float h, u32 c) { put(x, y, w, h, 84, FONT_RING + 4, 6, 6, c); }
static float wide(const char *s, float size) { float w = 0; for (; *s; s++) if (*s >= 32 && *s < 127) w += font_at[*s - 32][3]; return w * size / (16.f * FONT_SIZE); }
static void text(float x, float y, float size, const char *s, u32 c) {      // y: the top of the line
    float k = size / FONT_SIZE; for (; *s; s++) { if (*s < 32 || *s > 126) continue; const short *a = font_at[*s - 32]; if (*s != ' ') put(x + a[4] * k, y, a[2] * k, FONT_HIGH * k, a[0], a[1], a[2], FONT_HIGH, c); x += a[3] * k / 16; }
}
static void middle(float x, float y, float size, const char *s, u32 c) { text(x - wide(s, size) / 2, y, size, s, c); }

enum { DO_RESUME = 100, DO_STANDARD, DO_RESTART, DO_QUIT, HEAD = 200 };
typedef struct { const char *name; short rows[16]; const char *note[2]; } Tab;
static const Tab tabs[] = {
    { "Game", { DO_RESUME, S_VOLUME, S_TWO_SCREENS, DO_STANDARD, DO_RESTART, DO_QUIT, -1 }, { "In a course, Select takes the stocked item. On a world map it opens the list of courses.", 0 } },
    { "Display", { S_LINES, S_FPS60, S_AA, S_SHAPE, S_ZOOM, S_FOG, S_BRIGHT, S_CONTRAST, S_COLOUR, S_SHOW_FPS, DO_STANDARD, -1 }, { 0, 0 } },
    { "HUD", { S_HUD_ITEM, S_HUD_NAME, S_HUD_MEDALS, S_HUD_LIVES, S_HUD_SIZE, S_MENU_SIZE, S_DIM, DO_STANDARD, -1 }, { 0, 0 } },
    { "Controls", { S_CROSS, S_CIRCLE, S_SQUARE, S_TRIANGLE, S_L1, S_R1, S_L2, S_R2, S_STICK, S_STICK_TURNED, S_DEAD, S_RUMBLE, S_RUMBLE_SIZE, DO_STANDARD, -1 }, { 0, 0 } },
    { "Cheats", { S_INVINCIBLE, S_LIVES, S_TIMER, -1 }, { 0, 0 } },
    { "Textures", { S_HD, -1 }, { 0, 0 } },
    { "Co-op", { S_COOP, -1 }, { "Mario and Luigi play together, each with a controller. It starts with the next course.", "A player who is lost or left behind floats after the other: jump to come back." } },
};
enum { TABS = sizeof tabs / sizeof *tabs };
static int tab, row, sure, fps, fps_before; static u32 hint_until; static int count(int t) { int n = 0; while (tabs[t].rows[n] >= 0) n++; return n; }
void menu_second(void) { extern u32 gpu_shows(void); u32 now = gpu_shows(); fps = now - fps_before; fps_before = now; if (hint_until < 60) hint_until++; }
static void value(int id, char *s, int n) {
    const Setting *q = &settings[id]; if (q->names) snprintf(s, n, "%s", q->names[set[id] - q->low]); else snprintf(s, n, "%d%%", set[id]);
}
static void act(int id) {
    if (id < S_COUNT) { const Setting *q = &settings[id]; set[id] = set[id] + q->step > q->high ? q->names ? q->low : q->high : set[id] + q->step; return; }
    if (id == DO_RESUME) { menu_open = 0; return; }
    if (id == DO_STANDARD) { for (int i = 0; tabs[tab].rows[i] >= 0; i++) if (tabs[tab].rows[i] < S_COUNT) settings_standard(tabs[tab].rows[i], tabs[tab].rows[i]); return; }
    if (sure != id) { sure = id; return; }
    settings_save(); game_ends = id == DO_QUIT ? 1 : 2;
}
void menu_input(u32 held) {
    static u32 was; static int again; u32 hit = held & ~was; was = held;
    if (hit & M_OPEN) { menu_open = !menu_open; sure = 0; if (!menu_open) settings_save(); return; }
    if (!menu_open) return;
    if (held & 15) { if (hit & 15) again = 24; else if (--again <= 0) { hit |= held & 15; again = 5; } }
    if (hit & (M_PREV | M_NEXT)) { tab = (tab + (hit & M_NEXT ? 1 : TABS - 1)) % TABS; row = 0; sure = 0; return; }
    int n = count(tab); if (hit & M_UP) { row = (row + n - 1) % n; sure = 0; } if (hit & M_DOWN) { row = (row + 1) % n; sure = 0; }
    int id = tabs[tab].rows[row]; if (id < S_COUNT && hit & (M_LEFT | M_RIGHT)) { const Setting *q = &settings[id]; int v = set[id] + (hit & M_RIGHT ? q->step : -q->step); set[id] = v < q->low ? q->names ? q->high : q->low : v > q->high ? q->names ? q->low : q->high : v; }
    if (hit & M_OK) { act(id); if (!menu_open) settings_save(); }
    if (hit & M_BACK) { if (sure) sure = 0; else { menu_open = 0; settings_save(); } }
}
static void options(void) {
    enum { WHITE = 0xffffffff, SOFT = 0xffb9c4d6, RED = 0xffe5232b, GOLD = 0xffffd23f };
    box(0, 0, 1280, 720, 0xa0000000); box(150, 50, 980, 620, 0xf0182238); box(150, 50, 980, 64, RED); text(176, 62, 30, "Super Mario 3D Land", WHITE); const char *k = "L1 / R1: page"; text(1104 - wide(k, 20), 69, 20, k, WHITE);
    float x = 176; for (int i = 0; i < TABS; i++) { float w = wide(tabs[i].name, 23); if (i == tab) box(x - 10, 158, w + 20, 4, GOLD); text(x, 124, 23, tabs[i].name, i == tab ? WHITE : SOFT); x += w + 42; }
    int n = count(tab); float y = 178, h = n > 13 ? 32 : n > 11 ? 34 : 38, size = n > 11 ? 21 : 23;
    for (int i = 0; i < n; i++, y += h) {
        int id = tabs[tab].rows[i], on = i == row; if (on) box(166, y, 948, h - 3, 0xff2b4a86); u32 c = on ? WHITE : SOFT; float ty = y + (h - 3 - size * FONT_HIGH / FONT_SIZE) / 2;
        const char *name = id < S_COUNT ? settings[id].name : id == DO_RESUME ? "Back to the game" : id == DO_STANDARD ? "Standard settings for this page" : id == DO_RESTART ? sure == id ? "Restart now? Press Cross again" : "Restart" : sure == id ? "Quit now? Press Cross again" : "Quit"; text(184, ty, size, name, sure && sure == id ? GOLD : c);
        if (id >= S_COUNT) continue; char v[48]; value(id, v, sizeof v); float w = wide(v, size);
        if (settings[id].names) { text(1084 - w, ty, size, v, c); if (on) { text(1084 - w - 24, ty, size, "<", GOLD); text(1092, ty, size, ">", GOLD); } }
        else { const Setting *q = &settings[id]; float part = (float)(set[id] - q->low) / (q->high - q->low); text(1096 - w, ty, size, v, c); box(780, y + h / 2 - 4, 220, 5, 0xff44536f); box(780, y + h / 2 - 4, 220 * part, 5, on ? GOLD : SOFT); }
    }
    y += 12; const char *note[2] = { tabs[tab].note[0], tabs[tab].note[1] };
    if (tab == 5) { note[0] = hd_have() ? "The pack is read while you play: new textures come in after a moment the first time." : "To add a pack: put its .zip in a folder named 3dland on a USB drive, then start the game."; }
    if (tab == 1 && set[S_LINES]) note[0] = "1080p asks the most of the console. 720p is the lighter choice.";
    for (int i = 0; i < 2; i++) if (note[i]) { text(184, y, 20, note[i], SOFT); y += 28; }
    middle(640, 636, 20, "Cross: choose     Circle: back     Left / Right: change", SOFT);
}
static void place(const float *b, float *o) {   // of the touch screen's 320 x 240 to where it is shown
    float x, y, w, h; if (set[S_TWO_SCREENS]) { w = 384; h = 288; x = 896; y = 340.8f; } else { h = 7.2f * set[S_MENU_SIZE]; w = h * 4 / 3; x = (1280 - w) / 2; y = (720 - h) / 2; }
    o[0] = x + b[0] * w / 320; o[1] = x + b[1] * w / 320; o[2] = y + b[2] * h / 240; o[3] = y + b[3] * h / 240;
}
static void note(float y, const char *s) { float w = wide(s, 24); box(640 - w / 2 - 16, y, w + 32, 40, 0xb0000000); middle(640, y + 6, 24, s, 0xffffffff); }
int menu_paint(int *n) {
    np = 0; float b[4], o[4]; int kind = menu_open ? 0 : buttons_mark(b);
    if (kind) {
        place(b, o); if (kind == 2) put(o[0], o[2], o[1] - o[0], o[3] - o[2], 2, FONT_RING, 64, 64, 0xffffd23f);
        else { box(o[0] - 4, o[2] - 4, o[1] - o[0] + 8, 4, 0xffffd23f); box(o[0] - 4, o[3], o[1] - o[0] + 8, 4, 0xffffd23f); box(o[0] - 4, o[2], 4, o[3] - o[2], 0xffffd23f); box(o[1], o[2], 4, o[3] - o[2], 0xffffd23f); }
    }
    if (!menu_open && hud_on && set[S_HUD_ITEM] && touch.course && !touch.no_item) {      // the stocked item's button, by the item
        float h = .872f * set[S_HUD_SIZE], w = wide("Select", 20); int at = set[S_HUD_ITEM]; float x = at == 2 ? 6 + h / 2 : at == 3 ? 1274 - h / 2 : 640, y = at == 1 ? h + 10 : 720 - 6 - h - 32; if (x < w / 2 + 16) x = w / 2 + 16; if (x > 1264 - w / 2) x = 1264 - w / 2;
        box(x - w / 2 - 10, y, w + 20, 28, 0x90000000); middle(x, y + 2, 20, "Select", 0xffffffff);
    }
    if (!menu_open) {
        float y = 620; const char *who; for (int p = 0; p < 2; p++) { int s = mods_bubble(p, &who); if (!s) continue; char t[80]; snprintf(t, sizeof t, s == 2 ? "%s: jump to come back" : "%s floats along", who); note(y, t); y -= 48; }
        if (mods_playing() && !buttons_second()) note(y, "Player 2: turn on a second controller"); else if (hint_until >= 6 && hint_until < 14 && !mods_playing()) note(y, "Select + Start: options");
    }
    if (set[S_SHOW_FPS]) { char t[24]; snprintf(t, sizeof t, "%d fps", fps > 60 ? 60 : fps); float w = wide(t, 22); box(1280 - w - 40, 676, w + 20, 32, 0x90000000); text(1280 - w - 30, 679, 22, t, 0xffffffff); }
    if (menu_open) options();
    *n = np; return np > 0;
}
