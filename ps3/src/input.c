// The controller, as the 3DS's buttons and circle pad. The layout of the shared memory is after 3DNewLand's
// native/runtime/input.c (GPL-3.0-or-later).
#include "g3.h"
#include <io/pad.h>
static KObject *shared, *event; static u32 before, connected;
void input_bind(KObject *s, KObject *e) { shared = s; event = e; }
enum { A = 1, B = 2, SELECT = 4, START = 8, RIGHT = 0x10, LEFT = 0x20, UP = 0x40, DOWN = 0x80, R = 0x100, L = 0x200, X = 0x400, Y = 0x800, TOUCH = 1 << 20, C_RIGHT = 1 << 28, C_LEFT = 1 << 29, C_UP = 1 << 30 };
#define C_DOWN 0x80000000u
static void ring_time(u32 b, u32 i, u64 now) { if (i) return; wr32(b + 8, rd32(b)); wr32(b + 12, rd32(b + 4)); wr32(b, (u32)now); wr32(b + 4, (u32)(now >> 32)); }
void input_update(void) {
    static padData d; static int up; if (!up) { ioPadInit(7); up = 1; }
    padInfo2 in; if (ioPadGetInfo2(&in)) return;
    if (in.port_status[0] != connected) { connected = in.port_status[0]; k_log("controller: %s", connected ? "there" : "gone"); }
    if (connected & 1) { padData n; if (!ioPadGetData(0, &n) && n.len > 0) d = n; } else memset(&d, 0, sizeof d);
    u32 b = 0; int cx = 0, cy = 0;
    if (d.len > 0) {
        if (d.BTN_CROSS) b |= A; if (d.BTN_CIRCLE) b |= B; if (d.BTN_SQUARE) b |= Y; if (d.BTN_TRIANGLE) b |= X; if (d.BTN_START) b |= START; if (d.BTN_SELECT) b |= SELECT;
        if (d.BTN_L1 || d.BTN_L2) b |= L; if (d.BTN_R1 || d.BTN_R2) b |= R; if (d.BTN_RIGHT) b |= RIGHT; if (d.BTN_LEFT) b |= LEFT; if (d.BTN_UP) b |= UP; if (d.BTN_DOWN) b |= DOWN;
        { static int was; if (d.BTN_L3 && !was) cap_want = 1; was = d.BTN_L3; }
        float x = (float)d.ANA_L_H - 128.f, y = 128.f - (float)d.ANA_L_V, n = x * x + y * y;
        if (n > 24.f * 24.f) { float k = __builtin_sqrtf(n), g = (k - 24.f) / (120.f - 24.f); if (g > 1.f) g = 1.f; cx = (int)(x / k * g * 156.f); cy = (int)(y / k * g * 156.f); }
    }
    if (cx > 0x28) b |= C_RIGHT; if (cx < -0x28) b |= C_LEFT; if (cy > 0x28) b |= C_UP; if (cy < -0x28) b |= C_DOWN;
    u32 at = shared ? shared->addr : 0; if (at < 0x1000) return;
    u64 now = k_ticks(); u32 i = (rd32(at + 0x10) + 1) & 7, e = at + 0x28 + 16 * i; ring_time(at, i, now);
    wr32(e, b); wr32(e + 4, b & ~before); wr32(e + 8, ~b & before); wr16(e + 12, cx); wr16(e + 14, cy); wr32(at + 0x1C, b); wr16(at + 0x20, cx); wr16(at + 0x22, cy); wr32(at + 0x10, i); before = b;
    u32 t = at + 0xA8; i = (rd32(t + 0x10) + 1) & 7; ring_time(t, i, now); wr32(t + 0x20 + 8 * i, 0); wr32(t + 0x24 + 8 * i, 0); wr32(t + 0x18, 0); wr32(t + 0x1C, 0); wr32(t + 0x10, i);
    k_signal(event);
}
