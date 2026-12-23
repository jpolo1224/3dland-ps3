// texcheck: random textures of every format and size, decoded as for the PS3 (ps3/src/tex.c), against 3DNewLand's.
#include "pica_sw_.c"
#include "tex.h"
uint8_t *g_mem;
int main(void) {
    g_mem = malloc(1 << 22); uint32_t *o = malloc(1 << 22), r = 1; long bad = 0, n = 0; for (int i = 0; i < 1 << 20; i++) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; ((uint32_t *)g_mem)[i] = r; }
    for (int f = 0; f < 14; f++) for (int w = 8; w <= 256; w *= 2) for (int h = 8; h <= 256; h *= 2) {
        tex_decode(o, 4096, f, w, h); int s = w < h ? w : h, l = 0; while (1 << l < s) l++;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { uint32_t at = 0; for (int b = 0; b < l; b++) at |= (x >> b & 1) << 2 * b | (y >> b & 1) << (2 * b + 1); at |= ((x >> l) | (y >> l)) << 2 * l;
            uint32_t v = pica_texel(4096, f, w, x, h - 1 - y); v = (v & 0xff00ff00) | (v & 255) << 16 | (v >> 16 & 255); n++; if (o[at] != v && !bad++) printf("format %d %dx%d at %d,%d: %08x, not %08x\n", f, w, h, x, y, o[at], v); }
    }
    printf("%ld texels, %ld wrong\n", n, bad); return bad != 0;
}
