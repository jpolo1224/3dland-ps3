// The controllers, as the 3DS's buttons, circle pad and touch screen. The layout of the shared memory is after 3DNewLand's
// native/runtime/input.c, the feel of the vibration after its nl/rumble.cpp (GPL-3.0-or-later, GPL-2.0-or-later).
#include "g3.h"
#include "settings.h"
#include "single.h"
#include "buttons.h"
#include "menu.h"
#include <io/pad.h>
#include <math.h>
static KObject *shared, *event; static u32 before, connected = ~0u;
void input_bind(KObject *s, KObject *e) { shared = s; event = e; }
enum { A = 1, B = 2, SELECT = 4, START = 8, RIGHT = 0x10, LEFT = 0x20, UP = 0x40, DOWN = 0x80, R = 0x100, L = 0x200, X = 0x400, Y = 0x800, C_RIGHT = 1 << 28, C_LEFT = 1 << 29, C_UP = 1 << 30 };
#define C_DOWN 0x80000000u
static void ring_time(u32 b, u32 i, u64 now) { if (i) return; wr32(b + 8, rd32(b)); wr32(b + 12, rd32(b + 4)); wr32(b, (u32)now); wr32(b + 4, (u32)(now >> 32)); }
typedef struct { int here, x, y, rx; u32 buttons, menu; padData d; } Pad; static Pad pads[2]; static int port[2] = { -1, -1 };
static void stick(int h, int v, int *x, int *y) {
    float a = h - 128.f, b = 128.f - v, n = sqrtf(a * a + b * b), dead = 1.2f * set[S_DEAD]; *x = *y = 0; if (n <= dead) return; float g = (n - dead) / (120.f - dead); if (g > 1) g = 1; *x = a / n * g * 156; *y = b / n * g * 156;
}
static void read_pads(void) {
    padInfo2 in; if (ioPadGetInfo2(&in)) return; u32 there = 0; for (int i = 0; i < 7; i++) if (in.port_status[i] & 1) there |= 1u << i;
    if (there != connected) { connected = there; int n = 0; port[0] = port[1] = -1; for (int i = 0; i < 7 && n < 2; i++) if (there >> i & 1) port[n++] = i; k_log("%d controllers", n); }
    for (int p = 0; p < 2; p++) {
        Pad *q = &pads[p]; q->here = port[p] >= 0; padData n; if (!q->here) { memset(q, 0, sizeof *q); continue; } if (!ioPadGetData(port[p], &n) && n.len > 0) q->d = n; const padData *d = &q->d; if (d->len <= 0) continue;
        static const u16 to[7] = { 0, A, B, X, Y, L, R }; u32 b = 0;
        if (d->BTN_CROSS) b |= to[set[S_CROSS]]; if (d->BTN_CIRCLE) b |= to[set[S_CIRCLE]]; if (d->BTN_SQUARE) b |= to[set[S_SQUARE]]; if (d->BTN_TRIANGLE) b |= to[set[S_TRIANGLE]]; if (d->BTN_L1) b |= to[set[S_L1]]; if (d->BTN_R1) b |= to[set[S_R1]]; if (d->BTN_L2) b |= to[set[S_L2]]; if (d->BTN_R2) b |= to[set[S_R2]];
        if (d->BTN_START) b |= START; if (d->BTN_SELECT) b |= SELECT; if (d->BTN_RIGHT) b |= RIGHT; if (d->BTN_LEFT) b |= LEFT; if (d->BTN_UP) b |= UP; if (d->BTN_DOWN) b |= DOWN;
        stick(d->ANA_L_H, d->ANA_L_V, &q->x, &q->y); int ry; stick(d->ANA_R_H, d->ANA_R_V, &q->rx, &ry); if (q->x > 0x28) b |= C_RIGHT; if (q->x < -0x28) b |= C_LEFT; if (q->y > 0x28) b |= C_UP; if (q->y < -0x28) b |= C_DOWN; q->buttons = b;
        u32 m = 0; if (b & (UP | C_UP)) m |= M_UP; if (b & (DOWN | C_DOWN)) m |= M_DOWN; if (b & (LEFT | C_LEFT)) m |= M_LEFT; if (b & (RIGHT | C_RIGHT)) m |= M_RIGHT; if (d->BTN_CROSS) m |= M_OK; if (d->BTN_CIRCLE) m |= M_BACK; if (d->BTN_L1) m |= M_PREV; if (d->BTN_R1) m |= M_NEXT; if (d->BTN_START && d->BTN_SELECT) m |= M_OPEN; q->menu = m;
    }
}
int buttons_second(void) { return pads[1].here; }
int input_second(u32 *b, int *x, int *y) { *b = menu_open ? 0 : pads[1].buttons; *x = pads[1].x; *y = pads[1].y; return pads[1].here; }

// ---- vibration: the game's own shakes of the camera, and a life lost
static volatile float lens[2]; static volatile u32 lens_n; static volatile u64 pulse_end; static u64 death_at;
void rumble_lens(float down, float across) { lens[0] = down; lens[1] = across; lens_n++; }
void rumble_death(int taken) { u64 now = k_us(); if (taken && death_at && now - death_at < 5000000) return; if (!taken) death_at = now; pulse_end = now + 450000; }
static void rumble(void) {
    static float px, py, shake; static u32 seen; static u64 moved; static int last = -1; u64 now = k_us(); float x = lens[0], y = set[S_TWO_SCREENS] ? 0 : lens[1]; u32 n = lens_n;
    if (n != seen && (x != px || y != py)) { float s = hypotf(x - px, y - py); if (seen && s >= shake) { shake = s; moved = now; } px = x; py = y; } seen = n;
    if (now - moved > 100000) shake *= .757f; float k = (shake - .002f) / .028f; k = k < 0 ? 0 : k > 1 ? 1 : k; if (now < pulse_end) k = 1; if (!set[S_RUMBLE] || menu_open) k = 0; int v = k * set[S_RUMBLE_SIZE] * 2.55f; if (v == last) return; last = v;
    padActParam a; memset(&a, 0, sizeof a); a.large_motor = v; a.small_motor = v > 150; if (port[0] >= 0) ioPadSetActDirect(port[0], &a);
}
void input_update(void) {
    static int up, was_open, held; if (!up) { ioPadInit(7); up = 1; } read_pads(); menu_input(pads[0].menu); rumble();
    if (menu_open != was_open) { was_open = menu_open; k_pause(menu_open); held = 1; } if (menu_open) return;
    Pad p = pads[0]; if (held) { if (p.buttons & 0xFFF) p.buttons &= ~0xFFFu; else held = 0; } if ((p.menu & M_OPEN)) p.buttons = 0;      // what closed the options is not for the game
    int tx = 0, ty = 0, camera = !set[S_STICK] ? 0 : p.rx > 0x40 ? 1 : p.rx < -0x40 ? -1 : 0; if (set[S_STICK_TURNED]) camera = -camera; int t = buttons_touch(&p.buttons, camera, &tx, &ty); if (t & 2) p.x = p.y = 0; t &= 1;
    u32 b = p.buttons, at = shared ? shared->addr : 0; if (at < 0x1000) return;
    u64 now = k_ticks(); u32 i = (rd32(at + 0x10) + 1) & 7, e = at + 0x28 + 16 * i; ring_time(at, i, now);
    wr32(e, b); wr32(e + 4, b & ~before); wr32(e + 8, ~b & before); wr16(e + 12, p.x); wr16(e + 14, p.y); wr32(at + 0x1C, b); wr16(at + 0x20, p.x); wr16(at + 0x22, p.y); wr32(at + 0x10, i); before = b;
    u32 q = at + 0xA8, w = t ? (u32)ty << 16 | tx : 0; i = (rd32(q + 0x10) + 1) & 7; ring_time(q, i, now); wr32(q + 0x20 + 8 * i, w); wr32(q + 0x24 + 8 * i, t); wr32(q + 0x18, w); wr32(q + 0x1C, t); wr32(q + 0x10, i);
    k_signal(event);
}
