// After 3DNewLand's native/runtime/pica_sw.c, pica.c and nl/screen.cpp (GPL-3.0-or-later, src GPL-2.0-or-later), which found
// how the game's draws are told apart. Clip space here is the 3DS's: x runs up its screen, y from right to left.
#include "single.h"
void mods_map(void);
#include "pica.h"
#include "shade.h"
#include "buttons.h"
#include <math.h>
#include <string.h>
// The library's fmaxf and fminf hand each number over by way of memory, some 250 cycles a call on a PS3
static inline float most_of(float a, float b) { return b > a ? b : a; }
static inline float least_of(float a, float b) { return b < a ? b : a; }
#ifdef TEX_CHECK
extern uint8_t *g_mem;
static uint32_t rd32(uint32_t a) { uint32_t v; memcpy(&v, g_mem + a, 4); return v; }
static uint32_t pa_to_va(uint32_t p) { return p >= 0x20000000u ? p - 0x20000000u + 0x14000000u : p >= 0x18000000u && p < 0x18600000u ? p - 0x18000000u + 0x1F000000u : p; }
#else
#include "g3.h"
#endif
#define R pica.reg
#define NATIVE (400.f / 240.f)
#define SQUEEZE (15.f / 16.f)           // 5:3 in 16:9
#define MOST 900
int single = 1, map_open; Touch touch;
static unsigned frame, time_frame;
int hud_seen(void) { return time_frame && frame - time_frame < 16; }

// a texture by what is in it: the same for every player (3DNewLand's keys)
// The same few dozen come in every picture, so what they are is kept, and 64 of the words tell whether one is still the same.
static struct { uint32_t va, dim, fmt, key, some; } keys[128]; static unsigned nkeys;
static uint32_t whole_key(uint32_t va, uint32_t w, uint32_t h, uint32_t fmt, uint32_t n) { uint32_t k = 2166136261u ^ (w << 20 | h << 8 | fmt); for (uint32_t i = 0; i < n; i += 4) k = (k ^ rd32(va + i)) * 16777619u; return k ? k : 1; }
static uint32_t find_key(void) {
    static const uint8_t bits[16] = { 32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8 }; if (!(R[0x80] & 1)) return 0;
    uint32_t dim = R[0x82], w = dim >> 16 & 0x7ff, h = dim & 0x7ff, fmt = R[0x8E] & 15, n = w * h * bits[fmt] / 8, va = pa_to_va((R[0x85] & 0xfffffff) << 3); if (!n || va < 0x14000000u || va >= 0x1F600000u) return 0; if (n > 0x10000) n = 0x10000;
    uint32_t some = 7, step = n / 64 & ~3u; if (step < 4) step = 4; for (uint32_t i = 0; i + step <= n; i += step) some = (some << 5 | some >> 27) * 9 + rd32(va + i + (i / step * 4) % step);
    int at = -1; for (int i = 0; i < 128; i++) if (keys[i].va == va && keys[i].dim == dim && keys[i].fmt == fmt) { at = i; break; }
    if (at >= 0 && keys[at].some == some) {
#ifdef KEEP_CHECK
        extern unsigned key_wrong, key_same; key_same++; key_wrong += keys[at].key != whole_key(va, w, h, fmt, n);
#endif
        return keys[at].key;
    }
    if (at < 0) at = nkeys++ & 127;
    keys[at].va = va; keys[at].dim = dim; keys[at].fmt = fmt; keys[at].some = some; return keys[at].key = whole_key(va, w, h, fmt, n);
}
static int key_known; static uint32_t key_of(void) { static uint32_t k; if (!key_known) { k = find_key(); key_known = 1; } return k; }       // asked for several times in one draw
typedef struct { float x0, x1, y0, y1, w0, w1; int front; float u0, u1, v0, v1; } Box;
static int layout_camera(void) { const float *c = pica.cf[0], *d = pica.cf[3]; return c[0] == 0 && c[1] == 0 && c[2] > 0 && c[3] == 0 && d[1] == -1 && d[2] == 0 && d[3] == 0; }
static void shade_run(const uint32_t *ids, uint32_t first, uint32_t n, int sent, Box *b) {
    static uint8_t did[1024]; int once = ids != 0; if (once) for (uint32_t i = 0; i < n; i++) if (ids[i] - first >= sizeof did) { once = 0; break; } if (once) memset(did, 0, sizeof did);
    *b = (Box){ 1e9f, -1e9f, 1e9f, -1e9f, 1e30f, 0, 1, 1e9f, -1e9f, 1e9f, -1e9f };
    uint32_t step = n > 192 && !layout_camera() ? 5 : 1;       // a large mesh out in the world: its size does not hang on every corner
    for (uint32_t i = 0; i < n; i += step) {
        if (once) { if (did[ids[i] - first]) continue; did[ids[i] - first] = 1; }        // a corner of two triangles counts once
        float p[4], uv[2]; if (sent) shade_sent(i, p, uv); else shade_vertex(ids ? ids[i] : first + i, p, uv);
        if (!(p[3] > 1e-6f)) { b->front = 0; return; }
        float x = p[0] / p[3], y = p[1] / p[3]; if (x < b->x0) b->x0 = x; if (x > b->x1) b->x1 = x; if (y < b->y0) b->y0 = y; if (y > b->y1) b->y1 = y; if (p[3] < b->w0) b->w0 = p[3]; if (p[3] > b->w1) b->w1 = p[3]; if (b->w1 > b->w0 * 1.15f) return;
        b->u0 = least_of(b->u0, uv[0]); b->u1 = most_of(b->u1, uv[0]); b->v0 = least_of(b->v0, uv[1]); b->v1 = most_of(b->v1, uv[1]);
    }
}
// Most of the flat pieces are the same as a picture ago, and running their program for every corner took longer than all else
// here: what they came to is kept.
static struct { Mark m[4]; Box b[4]; uint32_t turn; } kept[512]; static struct { uint32_t of, deep; } looks[64]; static struct { Mark of; uint32_t seen[3]; } shapes[512][2]; static uint8_t shape_turn[512]; static unsigned nlooks; unsigned shade_runs, shade_kept, shade_deep, shade_corners; ShadeMost shade_most;
// Three corners at different depths, or one behind the camera: not flat, whatever the others are.
static int deep(const uint32_t *ids, uint32_t first, uint32_t n, int sent) {
    float w0 = 1e30f, w1 = 0; for (int i = 0; i < 3; i++) {
        uint32_t at = i == 0 ? 0 : i == 1 ? n / 2 : n - 1; float p[4], uv[2]; if (sent) shade_sent(at, p, uv); else shade_vertex(ids ? ids[at] : first + at, p, uv);
        if (!(p[3] > 1e-6f)) return 1; if (p[3] < w0) w0 = p[3]; if (p[3] > w1) w1 = p[3]; if (w1 > w0 * 1.15f) return 1;
    }
    return 0;
}
static int shade_all(const uint32_t *ids, uint32_t first, uint32_t n, int sent, int only_flat, Box *b) {
    if (!n || n > MOST) { *b = (Box){ 1e9f, -1e9f, 1e9f, -1e9f, 1e30f, 0, 1, 1e9f, -1e9f, 1e9f, -1e9f }; return 0; } if (sent) shade_program(); else shade_begin();
    uint32_t range = n, of = ((pica_program() * 31 + (R[0x2BA] & 0xffff)) * 31 + R[0x2B0]) * 31 + (sent ? 0 : R[0x202]);     // one program does many things: its switches tell them apart
    if (ids) { uint32_t hi = 0; for (uint32_t i = 0; i < n; i++) if (ids[i] > hi) hi = ids[i]; range = hi - first + 1; }
    unsigned l = 0; while (l < 64 && looks[l].of != of) l++; if (l == 64) { l = nlooks++ & 63; looks[l].of = of; looks[l].deep = 0; }
    if (only_flat && looks[l].deep) {      // the last one that was drawn like this was not flat: likely this one is not either
        if (deep(ids, first, n, sent)) {
#ifdef KEEP_CHECK
            Box c; shade_run(ids, first, n, sent, &c); extern unsigned kept_wrong, kept_deep; kept_deep++; kept_wrong += c.front && !(c.w1 > c.w0 * 1.15f);
#endif
            shade_deep++; b->front = 0; return 1;
        }
        looks[l].deep = 0;
    }
    if (range > 4096) { shade_run(ids, first, n, sent, b); shade_runs++; return 1; }
    // which constants count is kept for each shape: with those of all that one program ever drew, one that moves changed the marks of all
    Mark shape = shade_shape(first, range, sent, ids, n); int at = (shape.a ^ shape.b >> 7) & 511, way = shapes[at][1].of.a == shape.a && shapes[at][1].of.b == shape.b; uint32_t *seen_of;
    if (!way && (shapes[at][0].of.a != shape.a || shapes[at][0].of.b != shape.b)) { way = shape_turn[at]++ & 1; shapes[at][way].of = shape; memset(shapes[at][way].seen, 0, 12); } seen_of = shapes[at][way].seen;
    Mark m = shade_mark(shape, seen_of); int k = (m.a ^ m.b >> 9) & 511;
    for (int w = 0; w < 4; w++) if (kept[k].m[w].a == m.a && kept[k].m[w].b == m.b) {
        *b = kept[k].b[w]; shade_kept++;
#ifdef KEEP_CHECK
        Box c; shade_run(ids, first, n, sent, &c); extern unsigned kept_wrong; kept_wrong += memcmp(&c, b, sizeof c) != 0;
#endif
        return 1;
    }
    memset(shade_seen, 0, sizeof shade_seen); shade_run(ids, first, n, sent, b); shade_runs++; shade_corners += n; if (n > shade_most.n) shade_most = (ShadeMost){ n, range, R[0x82], b->w0, b->w1, b->front }; if (!b->front || b->w1 > b->w0 * 1.15f) looks[l].deep = 1; int more = 0; for (int i = 0; i < 3; i++) { more |= shade_seen[i] & ~seen_of[i]; seen_of[i] |= shade_seen[i]; }
    if (more) { m = shade_mark(shape, seen_of); k = (m.a ^ m.b >> 9) & 511; }
    int w = kept[k].turn++ & 3; kept[k].m[w] = m; kept[k].b[w] = *b; return 1;
}

// ---- the 3D screen
static float lens_x, lens_y;
static float aspect(void) {             // what the camera in the program's constants was made for, 0: there is none
    static int last = 86;
    for (int pass = 0; pass < 2; pass++) for (int k = pass ? 0 : last; k + 3 < 96; k++) {
        const float *a = pica.cf[k], *b = pica.cf[k + 1], *d = pica.cf[k + 3];
        if (a[0] == 0 && a[1] > 0 && fabsf(a[2]) < .25f && a[3] == 0 && b[0] < 0 && b[1] == 0 && fabsf(b[2]) < .25f && b[3] == 0 && d[0] == 0 && d[1] == 0 && d[2] == -1 && d[3] == 0) { last = k; lens_x = a[2]; lens_y = b[2]; rumble_lens(lens_x, lens_y); return a[1] / -b[0]; }
        if (!pass) break;
    }
    return 0;
}
typedef struct { float sx, sy, ox, oy; } Place;
static int world(Place *p) {            // camera.c made the camera wider: back to the game's own size, with more at the sides
    float a = aspect();
    if (a > NATIVE + .01f && a < 8) { float g = a / NATIVE; *p = (Place){ g, SQUEEZE * g * g, 0, 0 }; p->ox = p->sx * (1 - 1 / g) * lens_x; p->oy = p->sy * (1 - 1 / (g * g)) * lens_y; return 1; }
    if (a > NATIVE - .05f) { *p = (Place){ 1 / SQUEEZE, 1, 0, 0 }; return 1; }        // a camera of 5:3: as wide as the picture
    return 0;
}
static int still; int top_still(void) { return still; }
typedef struct { float x0, x1, y0, y1; } Rect;
static Rect now[256], groups[256]; static int nnow, ngroups; static unsigned seen;
static void make_groups(void) {         // pieces on one line belong together: "WORLD 1-1" is four draws
    static short parent[256]; for (int i = 0; i < nnow; i++) parent[i] = i;
#define ROOT(i) ({ int r_ = i; while (parent[r_] != r_) r_ = parent[r_]; r_; })
    for (int i = 0; i < nnow; i++) for (int j = i + 1; j < nnow; j++) {
        const Rect *a = &now[i], *b = &now[j]; float lap = least_of(a->x1, b->x1) - most_of(a->x0, b->x0), h = least_of(a->x1 - a->x0, b->x1 - b->x0);
        if (lap < .5f * h || a->y0 > b->y1 + .05f || b->y0 > a->y1 + .05f) continue; int p = ROOT(i), q = ROOT(j); if (p != q) parent[q] = p;
    }
    static short slot[256]; ngroups = 0; for (int i = 0; i < nnow; i++) if (ROOT(i) == i) { slot[i] = ngroups; groups[ngroups++] = now[i]; }
    for (int i = 0; i < nnow; i++) { Rect *g = &groups[slot[ROOT(i)]]; const Rect *b = &now[i]; if (b->x0 < g->x0) g->x0 = b->x0; if (b->x1 > g->x1) g->x1 = b->x1; if (b->y0 < g->y0) g->y0 = b->y0; if (b->y1 > g->y1) g->y1 = b->y1; }
    nnow = 0;
}
static int flat(const uint32_t *ids, uint32_t first, uint32_t n, int sent, Place *p) {     // 0: not the interface, 1 placed, 3 left out
    Box b; if (!shade_all(ids, first, n, sent, 1, &b) || !b.front || b.w1 > b.w0 * 1.15f) return 0;
    uint32_t dim = R[0x82], fmt = R[0x8E] & 15; int tex = R[0x80] & 1;
    if (tex && n <= 6 && b.x1 < 0 && b.y0 > .3f && ((dim == 0x400020 && fmt == 11 && key_of() == 0x64a44b66) || (dim == 0x200020 && fmt == 5 && key_of() == 0x257f31fa) || (dim == 0x80008 && fmt == 10 && key_of() == 0xdc38d7a7))) return 3;   // "3D"
    if (tex && n == 12 && dim == 0x400040 && fmt == 11 && b.x0 < -1.1f && b.x1 > 1.1f && b.y0 < -1.1f && b.y1 > 1.1f && key_of() == 0x93b139ce) return 3;      // the binoculars' edge
    if (tex && dim == 0x800080 && fmt == 11 && (key_of() == 0xed7fc8ed || key_of() == 0x0d7b4b9f)) { still = 1; *p = (Place){ 1, SQUEEZE, 0, 0 }; return 1; }  // the circle that closes on Mario
    if (tex && n == 24 && dim == 0x80008 && fmt == 10 && key_of() == 0xdc38d7a7) { still = 1; *p = (Place){ 1, SQUEEZE, 0, 0 }; return 1; }     // the black around it
    int across = b.y1 - b.y0 >= 1.96f, down = b.x1 - b.x0 >= 1.96f;
    if (across || down) {               // a panel, a curtain, a fade: as wide as the picture; a picture shown whole keeps its shape
        uint32_t w = dim >> 16 & 0x7ff, h = dim & 0x7ff; float u0 = b.u0, u1 = b.u1, v0 = b.v0, v1 = b.v1; int whole = 0;
        if (tex && w >= 64 && h >= 64) {
            whole = u0 >= -.01f && u1 <= 1.01f && v0 >= -.01f && v1 <= 1.01f && !(fabsf(u1 - u0 - 240.f / w) < .01f && fabsf(v1 - v0 - 400.f / h) < .01f);
        }
        if (!whole) { *p = (Place){ 1, 1, 0, 0 }; if (!across) { p->sy = SQUEEZE; p->oy = (b.y0 + b.y1) * .5f * (1 - SQUEEZE); } return 1; }
    }
    if (b.w0 > 1.5f && !layout_camera()) return 0;       // an effect, by the world's camera
    if (seen != frame) { seen = frame; make_groups(); }
    float cx = (b.x0 + b.x1) * .5f, cy = (b.y0 + b.y1) * .5f, my = cy;
    for (int i = 0; i < ngroups; i++) if (cx >= groups[i].x0 && cx <= groups[i].x1 && cy >= groups[i].y0 && cy <= groups[i].y1) { my = (groups[i].y0 + groups[i].y1) * .5f; break; }
    if (nnow < 256) now[nnow++] = (Rect){ b.x0, b.x1, b.y0, b.y1 };
    *p = (Place){ 1, SQUEEZE, 0, my < -1.f / 3 ? SQUEEZE - 1 : my > 1.f / 3 ? 1 - SQUEEZE : 0 };
    if (b.x1 >= .9f && b.y0 <= -.9f && cx > 1.f / 3) time_frame = frame ? frame : 1;
    return 1;
}
int top_draw(const uint32_t *ids, uint32_t first, uint32_t n, int sent, float fix[2][4]) {
    key_known = 0;
    Place p = { 1, 1, 0, 0 }; still = 0; int depth = R[0x107] & 1, shadow = (R[0x100] & 3) == 3; uint32_t t = (R[0x85] & 0xfffffff) << 3;
    if (depth && !shadow) { if (!world(&p)) p.sy = SQUEEZE; }
    else if (!depth && !(R[0x80] & 1 && t >= 0x18000000u && t < 0x18600000u)) { int k = flat(ids, first, n, sent, &p); if (k == 3) return 0; if (!k && !world(&p)) p = (Place){ 1, 1, 0, 0 }; }
    const float f[2][4] = { { 0, p.sy, 0, p.oy }, { p.sx, 0, 0, p.ox } }; memcpy(fix, f, sizeof f); return 1;
}

// ---- the touch screen
static int in(const uint32_t *l, int n, uint32_t k) { while (n--) if (l[n] == k) return 1; return 0; }
#define IN(l, k) in(l, sizeof l / 4, k)
static const uint32_t menus[] = { 0x4f79fdd0, 0x6f4d42ec, 0x0573b779, 0x4ea50f87, 0x9ff559b7, 0xad45bbfd, 0x171a67a3, 0xca1f3915, 0xafe5f24b, 0x6eda0dd8, 0xc092a841, 0xe581d045 }, guide[] = { 0xffb245fa, 0xaf0b94e4, 0xebe9c903, 0xdeba7f8d },
    course[] = { 0x42bb2088, 0xb9677785, 0x7a9afa54, 0x43275a89 }, map[] = { 0x249082f4, 0x552492bd, 0x92fff6da, 0x146c412f, 0x96b0a9a9, 0xd14c4afc, 0xb912b655, 0x2102ccb7, 0xa448ef7a };
static uint32_t had[64]; static int nhad, any, item; static float box[HUD_PIECES][4];
static int count(const uint32_t *l, int n) { int c = 0; for (int i = 0; i < nhad; i++) c += in(l, n, had[i]); return c; }
#define COUNT(l) count(l, sizeof l / 4)
void touch_begin(void) { buttons_seen_begin(); nhad = any = item = 0; for (int i = 0; i < HUD_PIECES; i++) { box[i][0] = box[i][2] = 1e9f; box[i][1] = box[i][3] = -1e9f; } }
int touch_draw(const uint32_t *ids, uint32_t first, uint32_t n, int sent, int *restart) {
    key_known = 0; uint32_t k = key_of(); *restart = 0; if (k && !in(had, nhad, k) && nhad < 64) had[nhad++] = k;
    Box b; int there = shade_all(ids, first, n, sent, 0, &b) && b.front;
    if (there) {        // not all of it is drawn with the touch screen's own view
        float vw = pica_f24(R[0x41]), vh = pica_f24(R[0x43]); int vx = R[0x68] & 0x3ff, vy = R[0x68] >> 16 & 0x3ff; if (vx & 0x200) vx -= 0x400; if (vy & 0x200) vy -= 0x400;
        if (vh == 200) item = 1;        // the stocked item's picture
        if (vw != 120 || vh != 160 || vx || vy) { b.x0 = ((b.x0 + 1) * vw + vx) / 120 - 1; b.x1 = ((b.x1 + 1) * vw + vx) / 120 - 1; b.y0 = ((b.y0 + 1) * vh + vy) / 160 - 1; b.y1 = ((b.y1 + 1) * vh + vy) / 160 - 1; }
    }
    if (there && k) { const float q[4] = { (1 - b.y1) * 160, (1 - b.y0) * 160, (1 - b.x1) * 120, (1 - b.x0) * 120 }; buttons_seen(k, q); if (k == 0x0a82e8f0 && buttons_marks_hidden()) return 0; }
    if (!single) return 1;
    int menu = k && IN(menus, k), over = COUNT(course) >= 2 || touch.course, onmap = COUNT(map) >= 2 || touch.map;
    if (there && b.x0 <= -.97f && b.x1 >= .97f && b.y0 <= -.97f && b.y1 >= .97f) return 0;       // its backdrop
    if (there && (k == 0x9657fbf8 || k == 0xca1f3915) && b.x0 <= -.94f && b.x1 >= .94f && b.y0 <= -.97f && b.y1 >= .97f) return 0;      // a question's, and its shadow: they would end where the touch screen did
    if (menu && !any) { any = 1; if (over || onmap || COUNT(guide) >= 2) *restart = 1; return 1; }      // a menu over a course or the guide to the buttons: what it lies on goes
    if (!over && !onmap) return 1;
    if (onmap && there && b.x1 < -.8f && !menu) return 0;                                         // "Return to HOME Menu"
    if (any) return menu || !there || b.x0 < .6f;                                                 // the course's own bar over a menu
    if (onmap) return 1;
    if (!there) return 0;
    float cx = (b.x0 + b.x1) * .5f, cy = (b.y0 + b.y1) * .5f; int g = -1;
    if (cx > .6f) g = b.y1 - b.y0 > 1.2f ? -1 : cy > .4f ? HUD_NAME : cy < -.3f ? HUD_LIVES : HUD_MEDALS; else if (b.x0 >= -.8f && b.x1 <= .6f && b.y0 >= -.5f && b.y1 <= .5f) g = HUD_ITEM;
    if (g < 0) return 0;
    float *q = box[g]; q[0] = least_of(q[0], b.x0); q[1] = most_of(q[1], b.x1); q[2] = least_of(q[2], b.y0); q[3] = most_of(q[3], b.y1); return 1;
}
// A question over the guide to the buttons (the first start asks one) has at least three of a menu's pieces
void touch_end(void) {
    int map_was = touch.map; buttons_seen_end();
    touch.menu = COUNT(menus) >= (COUNT(guide) < 2 ? 1 : 3); touch.course = COUNT(course) >= 2; touch.map = COUNT(map) >= 2; touch.item = item; memcpy(touch.box, box, sizeof box);
    if (touch.menu || !touch.map) map_open = 0;
    touch.kind = touch.menu || (touch.map && map_open) ? SCREEN_MENU : touch.course ? SCREEN_HUD : SCREEN_NONE; frame++; if (touch.map && !map_was) mods_map();
}
