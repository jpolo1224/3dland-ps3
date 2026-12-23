// After 3DNewLand's nl/screen.cpp (GPL-2.0-or-later), which found these places and rules.
#include "g3.h"
#include "single.h"
#include "settings.h"
#include "buttons.h"
#include "menu.h"
#include <math.h>
enum { A = 1, B = 2, SELECT = 4, L_ = 0x200, R_ = 0x100, RIGHT = 0x10000010, LEFT = 0x20000020, UP = 0x40000040 }; static const u32 DOWN = 0x80000080u;
enum { MARKS = 0x0a82e8f0, NOTEBOOK = 0x760e3712, COPY = 0x30d31362, ERASE = 0x7e51bbde, BUTTON = 0x4f79fdd0, TOUCHES = 120000 }; static const u32 TRACK = 0x92fff6da, MARIO = 0xb912b655, TAB_ON = 0xd29bd3ff, LUIGI = 0x0c300b4f;
typedef struct { u32 key; float b[4]; } Seen;
static struct { int n; Seen d[256]; } lists[3]; static volatile int whole; static int making = 1;      // one is made while the last whole one is read
void buttons_seen_begin(void) { making = (whole + 1) % 3; lists[making].n = 0; }
void buttons_seen(u32 key, const float b[4]) { int n = lists[making].n; if (n < 256) { lists[making].d[n].key = key; memcpy(lists[making].d[n].b, b, 16); lists[making].n = n + 1; } }
void buttons_seen_end(void) { __sync_synchronize(); whole = making; }
static volatile struct { int kind; float b[4]; } mark; static int focus; enum { NONE, ON_NOTEBOOK, ON_COPY, ON_ERASE };
int buttons_marks_hidden(void) { return focus == ON_NOTEBOOK; }
int buttons_mark(float b[4]) { for (int i = 0; i < 4; i++) b[i] = mark.b[i]; return mark.kind; }
static void show(int kind, float x0, float x1, float y0, float y1) { mark.b[0] = x0; mark.b[1] = x1; mark.b[2] = y0; mark.b[3] = y1; mark.kind = kind; }
static u64 until; static int tx, ty;
static void press(float x, float y) { tx = x; ty = y; until = k_us() + TOUCHES; }
static int inside(const float *a, const float *b) { float x = (a[0] + a[1]) / 2, y = (a[2] + a[3]) / 2; return x >= b[0] && x <= b[1] && y >= b[2] && y <= b[3]; }

// ---- the file select: a file's notebook (Left), and its Copy and Erase
static int files(u32 *buttons, u32 pressed, u32 *used) {
    const Seen *d = lists[whole].d; int n = lists[whole].n; static int last; const Seen *copy = 0, *erase = 0, *book = 0; float sel[4] = { 1e9f, -1e9f, 1e9f, -1e9f }, c[4], e[4], *o[2] = { c, e }; int marks = 0, have = 0, kind = 0;
    for (int i = 0; i < n; i++) { if (d[i].key == COPY) copy = &d[i]; if (d[i].key == ERASE) erase = &d[i]; if (d[i].key == MARKS) { marks = 1; sel[0] = fminf(sel[0], d[i].b[0]); sel[1] = fmaxf(sel[1], d[i].b[1]); sel[2] = fminf(sel[2], d[i].b[2]); sel[3] = fmaxf(sel[3], d[i].b[3]); } }
    if (copy && erase) {
        for (int i = 0; i < n; i++) if (d[i].key == BUTTON) for (int k = 0; k < 2; k++) if (!(have >> k & 1) && inside((k ? erase : copy)->b, d[i].b)) { const float *q = d[i].b; float w = q[1] - q[0], h = q[3] - q[2]; have |= 1 << k; o[k][0] = q[0] + .068f * w; o[k][1] = q[1] - .068f * w; o[k][2] = q[2] + .015f * h; o[k][3] = q[3] - .26f * h; break; }
        if (have == 3) kind = 2;
    } else if (marks) { kind = 1; for (int i = 0; i < n; i++) { float y = (d[i].b[2] + d[i].b[3]) / 2; if (d[i].key == NOTEBOOK && y >= sel[2] && y <= sel[3]) { book = &d[i]; break; } } }
    if (!kind && pressed & A) {                 // the demo of a title left alone: its one wide button knows Start and a finger only
        const float *q = 0; int many = 0; for (int i = 0; i < n; i++) if (d[i].key == BUTTON) { q = d[i].b; many++; }
        if (many == 1 && q[1] - q[0] > 300) { press((q[0] + q[1]) / 2, (q[2] + q[3]) / 2); *used |= A; *buttons &= ~A; }
    }
    if (kind != last) { focus = kind == 2 ? ON_COPY : NONE; last = kind; }
    if (!kind) { focus = NONE; return 0; }
    if (focus == ON_NOTEBOOK && !book) focus = NONE;
    u32 take = 0;
    if (kind == 1) {
        if (focus == NONE) { if (pressed & LEFT && book) { focus = ON_NOTEBOOK; take = pressed & LEFT; } }
        else { take = pressed & (A | B | LEFT | RIGHT); if (pressed & (RIGHT | B)) focus = NONE; else if (pressed & A) press((book->b[0] + book->b[1]) / 2, (book->b[2] + book->b[3]) / 2); }
    } else { take = pressed & (A | LEFT | RIGHT); if (pressed & LEFT) focus = ON_COPY; if (pressed & RIGHT) focus = ON_ERASE; if (pressed & A) { const float *q = o[focus == ON_ERASE]; press((q[0] + q[1]) / 2, (q[2] + q[3]) / 2); } }
    *used |= take; *buttons &= ~*used; const float *q = focus == ON_NOTEBOOK ? book->b : focus == ON_COPY ? c : focus == ON_ERASE ? e : 0; if (q) show(1, q[0], q[1], q[2], q[3]); return 1;
}
// ---- a world map's list of courses: L and R change the world, the stick goes along the courses, A goes there
static int map_list(u32 *buttons, u32 pressed, u32 *used) {
    const Seen *d = lists[whole].d; int n = lists[whole].n, tab = -1, best = 0; static int pick = -1, luigi; float col[32], track = 0, tab_y = 0, mario = -1, lx = 0, ly = 0, top = 0, end = 0; int nc = 0;
    if (!map_open) { pick = -1; luigi = 0; return 0; }
#define ICON(q) ((q).b[2] > 46 && (q).b[3] - (q).b[2] > 25 && (q).b[3] - (q).b[2] < 50 && (q).b[1] - (q).b[0] > 10 && (q).b[1] - (q).b[0] < 45)
    for (int i = 0; i < n; i++) {
        const float *b = d[i].b, x = (b[0] + b[1]) / 2, y = (b[2] + b[3]) / 2; u32 k = d[i].key; if (k == TRACK) track = y; if (k == MARIO) mario = x; if (k == LUIGI) { lx = x; ly = y; } if (k == TAB_ON) { tab = lrintf((x - 20) / 40); tab_y = y; }
        if (!ICON(d[i])) continue; int same = 0; for (int j = 0; j < n; j++) same += ICON(d[j]) && lrintf(d[j].b[2]) == lrintf(b[2]) && lrintf(d[j].b[3]) == lrintf(b[3]); if (same > best) { best = same; top = b[2]; end = b[3]; }
    }
    if (best >= 3) for (int i = 0; i < n; i++) {
        const float *b = d[i].b; if (!ICON(d[i]) || lrintf(b[2]) != lrintf(top) || lrintf(b[3]) != lrintf(end)) continue; float x = (b[0] + b[1]) / 2; int near = 0; for (int j = 0; j < nc; j++) near |= fabsf(col[j] - x) < 8;
        if (near || nc == 32) continue; int j = nc++; while (j && col[j - 1] > x) { col[j] = col[j - 1]; j--; } col[j] = x;
    }
    if (nc && (pick < 0 || pick >= nc)) { pick = 0; if (mario >= 0) for (int i = 1; i < nc; i++) if (fabsf(col[i] - mario) < fabsf(col[pick] - mario)) pick = i; }
    int was = luigi; if (ly <= 0 || pressed & (UP | LEFT | L_ | R_)) luigi = 0; else if (pressed & DOWN) luigi = 1;
    if (luigi) { if (pressed & A) press(lx, ly); }
    else if (nc && !was) { if (pressed & LEFT && pick > 0) pick--; if (pressed & RIGHT && pick < nc - 1) pick++; if (pressed & A && track > 0) press(col[pick], track); }
    if (pressed & (L_ | R_) && tab >= 0) { int to = tab + (pressed & R_ ? 1 : -1); if (to >= 0 && to < 8) { press(20 + 40 * to, tab_y); pick = -1; } }
    *used |= pressed & (A | L_ | R_ | UP | DOWN | LEFT | RIGHT); *buttons &= ~(*used | A | L_ | R_ | 0xF00000F0u);
    if (luigi) show(2, lx - 24, lx + 24, ly - 24, ly + 24); else if (nc && pick >= 0 && track > 0) show(2, col[pick] - 18, col[pick] + 18, track - 18, track + 18);
    return 1;
}
int buttons_touch(u32 *buttons, int camera, int *x, int *y) {
    static u32 was = ~0u, used; static int turned, item_was, back_held; static u64 ring, lift; u64 now = k_us(); u32 b = *buttons, pressed = b & ~was; was = b; used &= b; int taken = 0; mark.kind = 0;
    if (touch.map && !touch.menu) {     // Select brings its list up and puts it away, B puts it away
        if (pressed & SELECT) map_open = !map_open; else if (map_open && pressed & B) { map_open = 0; back_held = 1; }
        if (!(b & B)) back_held = 0; *buttons &= ~SELECT; if (map_open || back_held) *buttons &= ~B;
        taken = map_list(buttons, pressed, &used);
    } else { back_held = 0; if (!(touch.course && !touch.menu)) files(buttons, pressed, &used); else focus = NONE; }
    *buttons &= ~used; if (now < until) { *x = tx; *y = ty; return taken ? 3 : 1; }
    if (!touch.course || touch.menu) { turned = 0; item_was = b & SELECT; return taken ? 2 : 0; }
    int item = (b & SELECT) != 0; *buttons &= ~SELECT; if (item && !item_was) { ring = now + TOUCHES; if (turned) lift = now + 50000; } item_was = item;
    if (camera != turned) { if (camera && turned) lift = now + 50000; turned = camera; }
    if (now < lift) return 0;
    if (item || now < ring) { *x = 160; *y = 128; return 1; }
    if (camera) { *x = camera > 0 ? 290 : 240; *y = camera > 0 ? 165 : 205; return 1; }
    return 0;
}
