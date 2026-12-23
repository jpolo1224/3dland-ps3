// singlecheck <capture> <out.png> [options tab]: the one picture of both screens as single.c places it, roughly drawn (first
// texture only, no light), and the menu over it. To look at on the Mac.
#include "cap.h"
#include "pica.h"
#include "tex.h"
#include "shade.h"
#include "single.h"
#include "settings.h"
#include "menu.h"
#include "interp.h"
#include <math.h>
#define R pica.reg
enum { W = 1280, H = 720 };
uint8_t *g_mem; static float top[H][W][3], zb[H][W], low[720][960][4]; static int in_touch, tops, touches, left_out, hud, matched, still_n, frames;
void rumble_lens(float a, float b) { (void)a; (void)b; } void mods_map(void) {} int mods_bubble(int p, const char **n) { (void)p; (void)n; return 0; } int mods_playing(void) { return 0; } int hd_have(void) { return 1; } int buttons_second(void) { return 1; }
unsigned gpu_shows(void) { return 0; } volatile int game_ends; void k_log(const char *f, ...) { (void)f; } static uint64_t clock_; uint64_t k_us(void) { return clock_ += 16667; }
static uint32_t va_of(uint32_t p) { return p >= 0x20000000u ? p - 0x20000000u + 0x14000000u : p >= 0x18000000u ? p - 0x18000000u + 0x1F000000u : 0; }
static uint32_t tw, th, *tex; static uint32_t morton(uint32_t x, uint32_t y, uint32_t w, uint32_t h) { uint32_t s = w < h ? w : h, l = 0, o = 0; while (1u << l < s) l++; for (uint32_t i = 0; i < l; i++) o |= (x >> i & 1) << 2 * i | (y >> i & 1) << (2 * i + 1); return o | (x >> l) << 2 * l | (y >> l) << 2 * l; }
static void load(void) {
    static uint32_t keep[1024 * 1024], was[3]; tex = 0; if (!(R[0x80] & 1)) return; uint32_t va = va_of(R[0x85] << 3), dim = R[0x82], fmt = R[0x8E] & 15; th = dim & 0x7ff; tw = dim >> 16 & 0x7ff; if (fmt > 13 || !tw || !th || tw & (tw - 1) || th & (th - 1) || va < 0x14000000) return;
    if (was[0] != va || was[1] != dim || was[2] != fmt) { tex_decode(keep, va, fmt, tw, th); was[0] = va; was[1] = dim; was[2] = fmt; } tex = keep;
}
static void put(int x, int y, float z, float u, float v) {
    float c[4] = { .5f, .5f, .5f, .35f }; if (tex) { int a = (int)floorf(u * tw), b = (int)floorf(v * th); a = ((a % (int)tw) + tw) % tw; b = ((b % (int)th) + th) % th; uint32_t t = tex[morton(a, b, tw, th)]; c[0] = (t >> 16 & 255) / 255.f; c[1] = (t >> 8 & 255) / 255.f; c[2] = (t & 255) / 255.f; c[3] = (t >> 24) / 255.f; }
    if (in_touch) { float *o = low[y][x]; for (int i = 0; i < 3; i++) o[i] = o[i] * (1 - c[3]) + c[i] * c[3]; o[3] *= 1 - c[3]; return; }
    if (R[0x107] & 1) { if (z > zb[y][x]) return; if (c[3] > .5f) zb[y][x] = z; } float *o = top[y][x]; for (int i = 0; i < 3; i++) o[i] = o[i] * (1 - c[3]) + c[i] * c[3];
}
static void tri(const float a[5], const float b[5], const float c[5]) {     // x y z u v, z here 1 / w
    int w = in_touch ? 960 : W, h = in_touch ? 720 : H; float d = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); if (fabsf(d) < 1e-6f) return; int x0 = fmaxf(0, fminf(a[0], fminf(b[0], c[0]))), x1 = fminf(w - 1, fmaxf(a[0], fmaxf(b[0], c[0]))), y0 = fmaxf(0, fminf(a[1], fminf(b[1], c[1]))), y1 = fminf(h - 1, fmaxf(a[1], fmaxf(b[1], c[1])));
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) { float px = x + .5f, py = y + .5f, p = ((b[0] - px) * (c[1] - py) - (b[1] - py) * (c[0] - px)) / d, q = ((c[0] - px) * (a[1] - py) - (c[1] - py) * (a[0] - px)) / d, r = 1 - p - q; if (p < 0 || q < 0 || r < 0) continue; float iw = p * a[2] + q * b[2] + r * c[2]; put(x, y, -iw, (p * a[3] + q * b[3] + r * c[3]) / iw, (p * a[4] + q * b[4] + r * c[4]) / iw); }
}
static void draw(int kind) {
    uint32_t n = kind == 2 ? pica.imm_n : R[0x228], first = R[0x22A], ix = R[0x227], half = R[0x43] & 0xffffff; static uint32_t ids[70000]; if (!n || n > 65535 || (R[0x11E] & 0x7ff) != 240 || (R[0x11E] >> 12 & 0x3ff) != 399) return;
    int what = half == 0x464000 ? 2 : half == 0x469000 ? 1 : 0, re = 0; if (!what || (what == 1 && tops < 0)) return; if (kind == 1) { uint32_t iva = va_of(((R[0x200] & 0x1fffffff) << 3) + (ix & 0x7fffffff)); for (uint32_t i = 0; i < n; i++) ids[i] = ix >> 31 ? *(uint16_t *)(g_mem + iva + 2 * i) : g_mem[iva + i]; }
    float fix[2][4] = { { 0, 1, 0, 0 }, { 1, 0, 0, 0 } }; if (what == 2 && !in_touch) { in_touch = 1; touch_begin(); for (int y = 0; y < 720; y++) for (int x = 0; x < 960; x++) { low[y][x][0] = low[y][x][1] = low[y][x][2] = 0; low[y][x][3] = 1; } }
    if (what == 1) { if (!tops) interp_start(); tops++; } else touches++;
    int there = what == 1 ? top_draw(kind == 1 ? ids : 0, first, n, kind == 2, fix) : touch_draw(kind == 1 ? ids : 0, first, n, kind == 2, &re); if (re) for (int y = 0; y < 720; y++) for (int x = 0; x < 960; x++) { low[y][x][0] = low[y][x][1] = low[y][x][2] = 0; low[y][x][3] = 1; }
    if (!there) { left_out++; return; }
    if (what == 1) { IDraw *id = interp_new(); if (id) { memcpy(id->cf, pica.cf, sizeof id->cf); memcpy(id->own, pica.own, 12); memset(pica.own, 0, 12); id->key[0] = kind == 2 ? 0x10000 | R[0x2BA] : R[0x2BA] & 0xffff; id->key[1] = R[0x203]; id->key[2] = R[0x227]; id->key[3] = n; id->key[4] = R[0x80] & 7 ? R[0x85] : 0; id->key[5] = R[0x11D]; id->depth = R[0x107] & 1; id->writes = R[0x107] >> 12 & 1; id->stencil = R[0x105] & 1; id->still = top_still(); still_n += id->still; } }
    if (what == 1 && !(R[0x112] & 15)) return; load(); static float v[65536][5]; static uint8_t ok[65536]; if (kind != 2) shade_begin(); float w = in_touch ? 960 : W, h = in_touch ? 720 : H;
    for (uint32_t i = 0; i < n; i++) { float p[4], uv[2]; if (kind == 2) shade_sent(i, p, uv); else shade_vertex(kind == 1 ? ids[i] : first + i, p, uv); ok[i] = p[3] > 1e-4f; if (!ok[i]) continue; float x = 0, y = 0; for (int k = 0; k < 4; k++) { x += fix[0][k] * p[k]; y += fix[1][k] * p[k]; } v[i][0] = (1 - x / p[3]) / 2 * w; v[i][1] = (1 - y / p[3]) / 2 * h; v[i][2] = 1 / p[3]; v[i][3] = uv[0] / p[3]; v[i][4] = uv[1] / p[3]; }
    int m = R[0x25E] >> 8 & 3; for (uint32_t i = 0; i + 2 < n; i += m == 1 || m == 2 ? 1 : 3) { uint32_t a = m == 2 ? 0 : i; if (ok[a] && ok[i + 1] && ok[i + 2]) tri(v[a], v[i + 1], v[i + 2]); }
}
void pica_draw(int i) { draw(i); } void pica_draw_imm(void) { draw(2); }
const uint32_t *pica_jump(uint32_t pa, uint32_t n) { (void)n; return (uint32_t *)(cap_mem + va_of(pa)); }
static void over(float x0, float y0, float w, float h, float u0, float v0, float uw, float vh) { for (int y = y0; y < y0 + h; y++) for (int x = x0; x < x0 + w; x++) { if (x < 0 || y < 0 || x >= W || y >= H) continue; int a = (u0 + (x + .5f - x0) / w * uw) * 960, b = (v0 + (y + .5f - y0) / h * vh) * 720; if (a < 0 || b < 0 || a > 959 || b > 719) continue; float *t = low[b][a]; for (int i = 0; i < 3; i++) top[y][x][i] = t[i] + top[y][x][i] * t[3]; } }
static void piece(const float *b, float x, float y) { float bh = b[1] - b[0], bw = b[3] - b[2], h = .12115f * H * set[S_HUD_SIZE] / 100; if (bh < .01f || bw < .01f) return; float w = h * bw * 320 / (bh * 240), e = .0082f * H; over(x < 0 ? e : x > 0 ? W - e - w : (W - w) / 2, y < 0 ? e : H - e - h, w, h, (1 - b[3]) / 2, (1 - b[1]) / 2, bw / 2, bh / 2); }
int main(int argc, char **argv) {
    settings_standard(0, S_COUNT - 1); cap_open(argv[1]); g_mem = cap_mem; for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) zb[y][x] = 9; interp_open(); if (argc > 4) map_open = 1;
    for (int i = 0; i < ncaps; i++) {
        Part *p = &caps[i]; if (!strcmp(p->tag, "PICA")) memcpy(&pica, p->w, sizeof pica < p->size ? sizeof pica : p->size); if (!strcmp(p->tag, "LIST")) pica_list(p->w, p->arg, p->size);
        if (!strcmp(p->tag, "CMD ") && (p->w[0] & 0xff) == 3 && (p->w[4] & 0xffff) == 240) {
            if (p->w[4] >> 16 == 320 && in_touch) { touch_end(); in_touch = 0; if (argc > 4) map_open = 1; printf("touch: %d draws kind %d course %d map %d menu %d\n", touches, touch.kind, touch.course, touch.map, touch.menu); touches = 0; tops = 0; }
            else if (tops > 0) { int m = interp_match(); if (m) { static float cf[96][4]; int moved = 0; for (int k = 0; k < tops && k < INTERP_MOST; k++) (void)0; interp_middle(0, cf); (void)moved; } printf("top: %d draws, frame before %d, hud %d\n", tops, m, hud = hud_seen()); tops = -1; if (++frames == 1 && i < ncaps / 3) { } }
        }
    }
    printf("left out %d, still %d, time %d\n", left_out, still_n, hud);
    if (touch.kind == SCREEN_MENU) { for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int i = 0; i < 3; i++) top[y][x][i] *= 1 - set[S_DIM] / 100.f; float h = H * set[S_MENU_SIZE] / 100.f, w = h * 4 / 3; over((W - w) / 2, (H - h) / 2, w, h, 0, 0, 1, 1); }
    else if (touch.kind == SCREEN_HUD) { piece(touch.box[HUD_ITEM], 0, -1); piece(touch.box[HUD_NAME], -1, 1); piece(touch.box[HUD_MEDALS], 0, 1); piece(touch.box[HUD_LIVES], 1, 1); for (int i = 0; i < 4; i++) printf("  box %d: %.2f %.2f %.2f %.2f\n", i, touch.box[i][0], touch.box[i][1], touch.box[i][2], touch.box[i][3]); }
    if (argc > 3 && argv[3][0] != '-') { menu_input(M_OPEN); menu_input(0); for (int i = atoi(argv[3]); i > 0; i--) { menu_input(M_NEXT); menu_input(0); } }
    static uint32_t at[MENU_TEXTURE * MENU_TEXTURE]; menu_texture(at); int n; menu_paint(&n); printf("%d pieces\n", n);
    for (int i = 0; i < n; i++) { const MenuPiece *q = &menu_pieces[i]; for (int y = q->y0; y < q->y1; y++) for (int x = q->x0; x < q->x1; x++) { if (x < 0 || y < 0 || x >= W || y >= H) continue; int a = q->u0 + (x + .5f - q->x0) / (q->x1 - q->x0) * (q->u1 - q->u0), b = q->v0 + (y + .5f - q->y0) / (q->y1 - q->y0) * (q->v1 - q->v0); float al = (at[b * MENU_TEXTURE + a] >> 24) / 255.f * (q->colour >> 24) / 255.f; for (int k = 0; k < 3; k++) top[y][x][k] = top[y][x][k] * (1 - al) + (q->colour >> (16 - 8 * k) & 255) / 255.f * al; } }
    static uint8_t o[W * H * 3]; for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int i = 0; i < 3; i++) { float v = top[y][x][i]; o[(y * W + x) * 3 + i] = v < 0 ? 0 : v > 1 ? 255 : v * 255; } cap_png(argv[2], o, W, H); return 0;
}
