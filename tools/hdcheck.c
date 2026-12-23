// hdcheck <folder with a pack.zip> <capture>...: which of the game's textures a pack has, made as on the console and held
// against the game's own; all of the pack's pictures are made once too.
#include "cap.h"
#include "pica.h"
#include "tex.h"
#include "hd.h"
#include <math.h>
#include <pthread.h>
uint8_t *g_mem; static uint64_t seen[4096]; static int nseen, hits; static double worst = 1, flipped;
static void unblock(const uint8_t *o, int px[16][4]) {
    int a[8] = { o[0], o[1] }; for (int i = 1; i < 7; i++) a[i + 1] = o[0] > o[1] ? ((7 - i) * o[0] + i * o[1]) / 7 : i < 5 ? ((5 - i) * o[0] + i * o[1]) / 5 : i == 5 ? 0 : 255; uint64_t b = 0; for (int i = 0; i < 6; i++) b |= (uint64_t)o[2 + i] << 8 * i;
    int c[4][3]; for (int i = 0; i < 2; i++) { int v = o[8 + 2 * i] | o[9 + 2 * i] << 8, r = v >> 11, g = v >> 5 & 63, l = v & 31; c[i][0] = r << 3 | r >> 2; c[i][1] = g << 2 | g >> 4; c[i][2] = l << 3 | l >> 2; } for (int k = 0; k < 3; k++) { c[2][k] = (2 * c[0][k] + c[1][k]) / 3; c[3][k] = (c[0][k] + 2 * c[1][k]) / 3; }
    for (int i = 0; i < 16; i++) { int k = o[12 + i / 4] >> 2 * (i % 4) & 3; for (int j = 0; j < 3; j++) px[i][j] = c[k][j]; px[i][3] = a[b >> 3 * i & 7]; }
}
static double like(const uint32_t *own, const uint8_t *d, uint32_t w, uint32_t h, uint32_t W, uint32_t H, int flip) {     // how alike, -1 to 1, in colour times alpha
    double sa = 0, sb = 0, aa = 0, bb = 0, ab = 0, n = 0; uint32_t f = W / w;
    double *acc = calloc(w * h * 3, 8); for (uint32_t y = 0; y < H; y += 4) for (uint32_t x = 0; x < W; x += 4, d += 16) { int px[16][4]; unblock(d, px); for (int i = 0; i < 16; i++) { uint32_t X = (x + i % 4) / f, Y = (y + i / 4) / f; for (int c = 0; c < 3; c++) acc[(Y * w + X) * 3 + c] += px[i][c] * px[i][3] / 255. / f / f; } }
    extern uint32_t morton(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
    for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) { uint32_t v = own[morton(x, y, w, h)]; double al = (v >> 24) / 255.; for (int c = 0; c < 3; c++) { double a = (v >> (16 - 8 * c) & 255) * al, b = acc[((flip ? h - 1 - y : y) * w + x) * 3 + c]; sa += a; sb += b; aa += a * a; bb += b * b; ab += a * b; n++; } }
    free(acc); double va = aa - sa * sa / n, vb = bb - sb * sb / n; return va < n || vb < n ? 2 : (ab - sa * sb / n) / sqrt(va * vb);
}
uint32_t morton(uint32_t x, uint32_t y, uint32_t w, uint32_t h) { uint32_t s = w < h ? w : h, l = 0, o = 0; while (1u << l < s) l++; for (uint32_t i = 0; i < l; i++) o |= (x >> i & 1) << 2 * i | (y >> i & 1) << (2 * i + 1); return o | (x >> l) << 2 * l | (y >> l) << 2 * l; }
static uint32_t va_of(uint32_t p) { return p >= 0x20000000u ? p - 0x20000000u + 0x14000000u : 0; }
static void draw(void) {
    static const uint16_t at[3] = { 0x81, 0x91, 0x99 }, fm[3] = { 0x8E, 0x96, 0x9E };
    for (int u = 0; u < 3; u++) {
        if (!(pica.reg[0x80] >> u & 1)) continue; uint32_t dim = pica.reg[at[u] + 1], h = dim & 0x7ff, w = dim >> 16 & 0x7ff, fmt = pica.reg[fm[u]] & 15, va = va_of(pica.reg[at[u] + 4] << 3); if (!va || fmt > 13 || !w || !h || w & (w - 1) || h & (h - 1)) continue;
        uint64_t k = hd_hash(va, w * h * tex_bits[fmt] / 8); int i = 0; while (i < nseen && seen[i] != k) i++; if (i < nseen || nseen == 4096) continue; seen[nseen++] = k;
        int id = hd_look(k, w, h, fmt); if (id < 0) continue; hits++;
        uint32_t W, H, l, b, *own = malloc(w * h * 4); uint8_t *d = hd_make(id, &W, &H, &l, &b); if (!d) { printf("  %016llx %ux%u could not be made\n", (unsigned long long)k, w, h); continue; }
        tex_decode(own, va, fmt, w, h); double a = like(own, d, w, h, W, H, 0), f = like(own, d, w, h, W, H, 1); if (a < 2) { if (a < worst) worst = a; if (f > a + .02) flipped++; if (a < .6) printf("  %016llx %ux%u -> %ux%u: alike %.2f, turned over %.2f\n", (unsigned long long)k, w, h, W, H, a, f); } free(d); free(own);
    }
}
void pica_draw(int i) { (void)i; draw(); } void pica_draw_imm(void) { draw(); }
const uint32_t *pica_jump(uint32_t pa, uint32_t n) { (void)n; return (uint32_t *)(cap_mem + (pa >= 0x20000000 ? pa - 0x20000000 + 0x14000000 : pa - 0x18000000 + 0x1F000000)); }
static int next, all, bad; static uint64_t sum; static pthread_mutex_t M = PTHREAD_MUTEX_INITIALIZER;
static void *maker(void *x) { for (;;) { pthread_mutex_lock(&M); int i = next++; pthread_mutex_unlock(&M); if (i >= all) return x; uint32_t W, H, l, b; uint8_t *d = hd_make(i, &W, &H, &l, &b); pthread_mutex_lock(&M); if (d) sum += b; else { bad++; printf("  picture %d cannot be made\n", i); } pthread_mutex_unlock(&M); free(d); } }
int main(int argc, char **argv) {
    all = hd_open(argv[1]); printf("%d pictures\n", all);
    for (int a = 2; a < argc; a++) { ncaps = 0; cap_open(argv[a]); g_mem = cap_mem; for (int i = 0; i < ncaps; i++) { Part *p = &caps[i]; if (!strcmp(p->tag, "PICA")) memcpy(&pica, p->w, sizeof pica); if (!strcmp(p->tag, "LIST")) pica_list(p->w, p->arg, p->size); } printf("%s: %d textures so far, %d in the pack\n", argv[a], nseen, hits); }
    printf("least alike %.2f, better turned over: %.0f\n", worst, flipped); pthread_t t[6]; for (int i = 0; i < 6; i++) pthread_create(&t[i], 0, maker, 0); for (int i = 0; i < 6; i++) pthread_join(t[i], 0); printf("all made: %d wrong, %llu MB\n", bad, (unsigned long long)sum >> 20); return 0;
}
