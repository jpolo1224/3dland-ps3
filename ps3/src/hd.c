#include "hd.h"
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <zlib.h>
#ifdef TEX_CHECK
extern uint8_t *g_mem;
static uint32_t word(uint32_t a) { uint32_t v; memcpy(&v, g_mem + a, 4); return v; }
#else
#include "g3.h"
#include "rsx.h"
#include <malloc.h>
#include <ppu-lv2.h>
#include <sys/mutex.h>
#include <sys/cond.h>
#include <sys/systime.h>
static uint32_t word(uint32_t a) { return *(uint32_t *)P(a); }
#endif
static uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

// ---- the packs' hash: CityHash64 (Copyright (c) 2011 Google, Inc., MIT license), over at least 32 bytes in whole words
#define K0 0xc3a5c85c97cb3127ull
#define K1 0xb492b66fbe98f273ull
#define K2 0x9ae16a3b2f90404full
#define F(o) (word(s + (o)) | (uint64_t)word(s + (o) + 4) << 32)
#define ROT(v, n) ((v) >> (n) | (v) << (64 - (n)))
static uint64_t mix(uint64_t v) { return v ^ v >> 47; }
static uint64_t two(uint64_t u, uint64_t v, uint64_t m) { uint64_t a = mix((u ^ v) * m), b = mix((v ^ a) * m); return b * m; }
#define TWO(u, v) two(u, v, 0x9ddfea08eb382d69ull)
typedef struct { uint64_t a, b; } Two;
static Two weak(uint32_t s, uint64_t a, uint64_t b) { uint64_t w = F(0), x = F(8), y = F(16), z = F(24), c; a += w; b = ROT(b + a + z, 21); c = a; a += x; a += y; b += ROT(a, 44); return (Two){ a + z, b + c }; }
uint64_t hd_hash(uint32_t s, uint32_t n) {
    if (n < 32 || n & 7) return 0;
    if (n == 32) { uint64_t m = K2 + 64, a = F(0) * K1, b = F(8), c = F(24) * m, d = F(16) * K2; return two(ROT(a + b, 43) + ROT(c, 30) + d, a + ROT(b + K2, 18) + c, m); }
    if (n <= 64) {
        uint64_t m = K2 + n * 2, a = F(0) * K2, b = F(8), c = F(n - 24), d = F(n - 32), e = F(16) * K2, f = F(24) * 9, g = F(n - 8), h = F(n - 16) * m, u = ROT(a + g, 43) + (ROT(b, 30) + c) * 9, v = ((a + g) ^ d) + f + 1;
        uint64_t w = __builtin_bswap64((u + v) * m) + h, x = ROT(e + f, 42) + c, y = (__builtin_bswap64((v + w) * m) + g) * m, z = e + f + c; a = __builtin_bswap64((x + z) * m + y) + b; b = mix((z + a) * m + d + h) * m; return b + x;
    }
    uint64_t x = F(n - 40), y = F(n - 16) + F(n - 56), z = TWO(F(n - 48) + n, F(n - 24)); Two v = weak(s + n - 64, n, z), w = weak(s + n - 32, y + K1, x); x = x * K1 + F(0);
    for (n = (n - 1) & ~63u; n; n -= 64, s += 64) { x = ROT(x + y + v.a + F(8), 37) * K1; y = ROT(y + v.b + F(48), 42) * K1; x ^= w.b; y += v.a + F(40); z = ROT(z + w.a, 33) * K1; v = weak(s, v.b * K1, x + w.a); w = weak(s + 32, z + w.b, y + F(16)); uint64_t t = z; z = x; x = t; }
    return TWO(TWO(v.a, w.a) + mix(y) * K1 + z, TWO(v.b, w.b) + x);
}

// ---- the zip files
typedef struct { uint64_t hash; uint32_t at, packed, w, h; uint8_t fmt, zip, method; } Entry;
static Entry *list; static int nlist, room_; static char zips[8][200], folder[160]; static int nzips;
static int entry(const char *n, Entry *e) {
    const char *q = strrchr(n, '/'); q = q ? q + 1 : n; size_t l = strlen(q); unsigned long long h; unsigned w, hh, f; if (l < 5 || strcasecmp(q + l - 4, ".png")) return 0;
    if (sscanf(q, "tex1_%ux%u_%llx_%u", &w, &hh, &h, &f) != 4 || !w || !hh || w > 1024 || hh > 1024 || f > 13) return 0; const char *m = strstr(q, "_mip"); if (m && m[4] != '0') return 0;
    e->hash = h; e->w = w; e->h = hh; e->fmt = f; return 1;
}
static void read_zip(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return; static uint8_t end[65558]; fseek(f, 0, SEEK_END); long size = ftell(f), n = size < (long)sizeof end ? size : (long)sizeof end, p; fseek(f, size - n, SEEK_SET); if (fread(end, 1, n, f) != (size_t)n) n = 0;
    for (p = n - 22; p >= 0 && le32(end + p) != 0x06054b50; p--) { }
    if (p < 0) { fclose(f); return; }
    uint32_t bytes = le32(end + p + 12), at = le32(end + p + 16); uint8_t *d = bytes < (16u << 20) ? malloc(bytes + 1) : 0; if (!d || fseek(f, at, SEEK_SET) || fread(d, 1, bytes, f) != bytes) { free(d); fclose(f); return; }
    for (uint32_t i = 0; i + 46 <= bytes && le32(d + i) == 0x02014b50;) {
        uint32_t nl = le16(d + i + 28), next = i + 46 + nl + le16(d + i + 30) + le16(d + i + 32); if (next > bytes) break; char name[512]; uint32_t c = nl < 511 ? nl : 511; memcpy(name, d + i + 46, c); name[c] = 0; Entry e; memset(&e, 0, sizeof e);
        if (entry(name, &e) && (le16(d + i + 10) == 0 || le16(d + i + 10) == 8) && !(le16(d + i + 8) & 1)) {
            e.method = le16(d + i + 10); e.packed = le32(d + i + 20); e.at = le32(d + i + 42); e.zip = nzips; if (nlist == room_) { room_ = room_ ? room_ * 2 : 512; list = realloc(list, room_ * sizeof *list); if (!list) { nlist = room_ = 0; break; } } list[nlist++] = e;
        }
        i = next;
    }
    free(d); fclose(f); if (nzips < 8) snprintf(zips[nzips++], sizeof zips[0], "%s", path);
}
int hd_open(const char *dir) {
    snprintf(folder, sizeof folder, "%s", dir); DIR *d = opendir(dir); struct dirent *e; if (!d) return 0;
    while (nzips < 8 && (e = readdir(d))) { size_t l = strlen(e->d_name); if (e->d_name[0] == '.' || l < 5 || strcasecmp(e->d_name + l - 4, ".zip")) continue; char p[200]; if ((size_t)snprintf(p, sizeof p, "%s/%s", dir, e->d_name) < sizeof p) read_zip(p); }
    closedir(d); return nlist;
}
int hd_look(uint64_t h, uint32_t w, uint32_t hh, uint32_t fmt) { for (int i = 0; h && i < nlist; i++) if (list[i].hash == h && list[i].w == w && list[i].h == hh && list[i].fmt == fmt) return i; return -1; }

// ---- a picture, row by row: some are 4096 across, more than there is memory for at once
typedef struct { FILE *f; uint32_t left; z_stream z; int packed, ended; uint8_t in[16384]; } Stream;
static int get(Stream *s, uint8_t *to, uint32_t n) {
    if (!s->packed) { if (n > s->left || fread(to, 1, n, s->f) != n) return 0; s->left -= n; return 1; }
    s->z.next_out = to; s->z.avail_out = n;
    while (s->z.avail_out) {
        if (!s->z.avail_in) { uint32_t m = s->left < sizeof s->in ? s->left : sizeof s->in; if (!m || fread(s->in, 1, m, s->f) != m) return 0; s->left -= m; s->z.next_in = s->in; s->z.avail_in = m; }
        int r = inflate(&s->z, Z_NO_FLUSH); if (r != Z_OK && !(r == Z_STREAM_END && !s->z.avail_out)) return 0;
    }
    return 1;
}
typedef struct { Stream s; z_stream z; uint32_t left; uint8_t in[8192], pal[256][4]; int done; } Png;
static int idat(Png *p, uint8_t *to, uint32_t n) {
    p->z.next_out = to; p->z.avail_out = n;
    while (p->z.avail_out) {
        if (!p->z.avail_in) {
            while (!p->left) { uint8_t h[12]; if (!get(&p->s, h, 12) || memcmp(h + 8, "IDAT", 4)) return 0; p->left = be32(h + 4); }     // the last one's checksum, the next one's size and name
            uint32_t m = p->left < sizeof p->in ? p->left : sizeof p->in; if (!get(&p->s, p->in, m)) return 0; p->left -= m; p->z.next_in = p->in; p->z.avail_in = m;
        }
        int r = inflate(&p->z, Z_NO_FLUSH); if (r != Z_OK && !(r == Z_STREAM_END && !p->z.avail_out)) return 0;
    }
    return 1;
}
static uint8_t paeth(int a, int b, int c) { int p = a + b - c, x = abs(p - a), y = abs(p - b), z = abs(p - c); return x <= y && x <= z ? a : y <= z ? b : c; }
static uint8_t *rows(Png *p, const Entry *e, uint32_t *tw, uint32_t *th) {        // as r g b a, the last row first
    uint8_t h[33]; static const uint8_t sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 }; if (!get(&p->s, h, 33) || memcmp(h, sig, 8) || memcmp(h + 12, "IHDR", 4)) return 0;
    uint32_t w = be32(h + 16), hh = be32(h + 20), depth = h[24], type = h[25]; if (h[28] || (depth != 8 && !(depth < 8 && depth && (type == 0 || type == 3))) || !w || !hh || w > 16384 || hh > 16384 || type == 1 || type > 6 || type == 5) return 0;
    uint32_t n = type == 0 || type == 3 ? 1 : type == 2 ? 3 : type == 4 ? 2 : 4, W = e->w, H = e->h; while (W * 2 <= w && H * 2 <= hh && W * 2 <= e->w * 4 && W * 2 <= 1024 && H * 2 <= 1024) { W *= 2; H *= 2; }
    if (w % W || hh % H) return 0;
    uint32_t fx = w / W, fy = hh / H; memset(p->pal, 255, sizeof p->pal);
    for (;;) { if (!get(&p->s, h, 8)) return 0; uint32_t l = be32(h); if (!memcmp(h + 4, "IDAT", 4)) { p->left = l; break; }
        uint8_t b[772]; if ((!memcmp(h + 4, "PLTE", 4) || !memcmp(h + 4, "tRNS", 4)) && l <= 768) { if (!get(&p->s, b, l + 4)) return 0; if (h[4] == 'P') for (uint32_t i = 0; i < l / 3; i++) memcpy(p->pal[i], b + 3 * i, 3); else if (type == 3) for (uint32_t i = 0; i < l && i < 256; i++) p->pal[i][3] = b[i]; }
        else for (l += 4; l;) { uint32_t m = l < sizeof b ? l : sizeof b; if (!get(&p->s, b, m)) return 0; l -= m; } }
    uint32_t bytes = (w * n * depth + 7) / 8, most = (1u << depth) - 1; uint8_t *row = calloc(1, bytes + 1), *up = calloc(1, bytes + 1), *out = malloc(W * H * 4); uint32_t *sum = calloc(W, 20); int ok = row && up && out && sum;
    for (uint32_t y = 0; ok && y < hh; y++) {
        if (!idat(p, row, bytes + 1)) { ok = 0; break; }
        uint8_t *c = row + 1, *u = up + 1;
        switch (row[0]) { case 0: break; case 1: for (uint32_t i = n; i < bytes; i++) c[i] += c[i - n]; break; case 2: for (uint32_t i = 0; i < bytes; i++) c[i] += u[i]; break;
        case 3: for (uint32_t i = 0; i < bytes; i++) c[i] += ((i >= n ? c[i - n] : 0) + u[i]) >> 1; break; case 4: for (uint32_t i = 0; i < bytes; i++) c[i] += paeth(i >= n ? c[i - n] : 0, u[i], i >= n ? u[i - n] : 0); break; default: ok = 0; }
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t *q = c + x * n; uint8_t small; uint32_t r, g, b, a = 255; if (depth < 8) { small = c[x * depth / 8] >> (8 - depth - x * depth % 8) & most; if (!type) small = small * 255 / most; q = &small; } if (type == 3) { const uint8_t *z = p->pal[*q]; r = z[0]; g = z[1]; b = z[2]; a = z[3]; } else if (n < 3) { r = g = b = q[0]; if (n == 2) a = q[1]; } else { r = q[0]; g = q[1]; b = q[2]; if (n == 4) a = q[3]; }
            uint32_t *t = sum + x / fx * 5, k = a + 1; t[0] += r * k; t[1] += g * k; t[2] += b * k; t[3] += a; t[4] += k;
        }
        if (y % fy == fy - 1) { uint8_t *o = out + (H - 1 - y / fy) * W * 4; for (uint32_t x = 0; x < W; x++, o += 4) { uint32_t *t = sum + x * 5; for (int i = 0; i < 3; i++) o[i] = (t[i] + t[4] / 2) / t[4]; o[3] = (t[3] + fx * fy / 2) / (fx * fy); } memset(sum, 0, W * 20); }
        uint8_t *t = row; row = up; up = t;
    }
    free(row); free(up); free(sum); if (!ok) { free(out); return 0; } *tw = W; *th = H; return out;
}

// ---- DXT5
static uint32_t to565(const float *c) { int r = c[0] * 31 / 255 + .5f, g = c[1] * 63 / 255 + .5f, b = c[2] * 31 / 255 + .5f; r = r < 0 ? 0 : r > 31 ? 31 : r; g = g < 0 ? 0 : g > 63 ? 63 : g; b = b < 0 ? 0 : b > 31 ? 31 : b; return r << 11 | g << 5 | b; }
static void block(const uint8_t *px, uint8_t *o) {
    int a0 = 0, a1 = 255; for (int i = 0; i < 16; i++) { int a = px[4 * i + 3]; if (a > a0) a0 = a; if (a < a1) a1 = a; } uint64_t bits = 0;
    if (a0 > a1) for (int i = 0; i < 16; i++) { int k = ((a0 - px[4 * i + 3]) * 14 + (a0 - a1)) / (2 * (a0 - a1)); bits |= (uint64_t)(k == 0 ? 0 : k == 7 ? 1 : k + 1) << 3 * i; }     // 0 is the most, 1 the least, 2-7 between
    o[0] = a0; o[1] = a1; for (int i = 0; i < 6; i++) o[2 + i] = bits >> 8 * i;
    float mean[3] = { 0 }, n = 0, cov[6] = { 0 }, lo[3] = { 255, 255, 255 }, hi[3] = { 0 };
    for (int i = 0; i < 16; i++) { if (px[4 * i + 3] < 8 && a0 >= 8) continue; n++; for (int c = 0; c < 3; c++) { float v = px[4 * i + c]; mean[c] += v; if (v < lo[c]) lo[c] = v; if (v > hi[c]) hi[c] = v; } }
    for (int c = 0; c < 3; c++) mean[c] /= n;
    for (int i = 0; i < 16; i++) { if (px[4 * i + 3] < 8 && a0 >= 8) continue; float r = px[4 * i] - mean[0], g = px[4 * i + 1] - mean[1], b = px[4 * i + 2] - mean[2]; cov[0] += r * r; cov[1] += r * g; cov[2] += r * b; cov[3] += g * g; cov[4] += g * b; cov[5] += b * b; }
    float d[3] = { hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2] }, len = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    for (int k = 0; k < 5 && len > 0; k++) { float r = cov[0] * d[0] + cov[1] * d[1] + cov[2] * d[2], g = cov[1] * d[0] + cov[3] * d[1] + cov[4] * d[2], b = cov[2] * d[0] + cov[4] * d[1] + cov[5] * d[2], l = sqrtf(r * r + g * g + b * b); if (!(l > 1e-6f)) break; d[0] = r / l; d[1] = g / l; d[2] = b / l; len = 1; }
    if (len > 0) { float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]); for (int c = 0; c < 3; c++) d[c] /= l; }
    float t0 = 1e9f, t1 = -1e9f; for (int i = 0; i < 16; i++) { if (px[4 * i + 3] < 8 && a0 >= 8) continue; float t = (px[4 * i] - mean[0]) * d[0] + (px[4 * i + 1] - mean[1]) * d[1] + (px[4 * i + 2] - mean[2]) * d[2]; if (t < t0) t0 = t; if (t > t1) t1 = t; }
    float in = (t1 - t0) / 32, e0[3], e1[3]; for (int c = 0; c < 3; c++) { e0[c] = mean[c] + d[c] * (t1 - in); e1[c] = mean[c] + d[c] * (t0 + in); }
    uint32_t c0 = to565(e0), c1 = to565(e1), idx = 0; if (c0 < c1) { uint32_t t = c0; c0 = c1; c1 = t; } int p[4][3]; uint32_t cc[2] = { c0, c1 };
    for (int i = 0; i < 2; i++) { int r = cc[i] >> 11, g = cc[i] >> 5 & 63, b = cc[i] & 31; p[i][0] = r << 3 | r >> 2; p[i][1] = g << 2 | g >> 4; p[i][2] = b << 3 | b >> 2; } for (int c = 0; c < 3; c++) { p[2][c] = (2 * p[0][c] + p[1][c]) / 3; p[3][c] = (p[0][c] + 2 * p[1][c]) / 3; }
    if (c0 != c1) for (int i = 0; i < 16; i++) { int best = 0, least = 1 << 30; for (int k = 0; k < 4; k++) { int r = px[4 * i] - p[k][0], g = px[4 * i + 1] - p[k][1], b = px[4 * i + 2] - p[k][2], e = r * r + g * g + b * b; if (e < least) { least = e; best = k; } } idx |= (uint32_t)best << 2 * i; }
    o[8] = c0; o[9] = c0 >> 8; o[10] = c1; o[11] = c1 >> 8; for (int i = 0; i < 4; i++) o[12 + i] = idx >> 8 * i;
}
uint8_t *hd_make(int id, uint32_t *ow, uint32_t *oh, uint32_t *levels, uint32_t *bytes) {
    const Entry *e = &list[id]; Png *p = calloc(1, sizeof *p); if (!p) return 0; uint8_t h[30], *px = 0, *out = 0; uint32_t w = 0, hh = 0; p->s.f = fopen(zips[e->zip], "rb");
    if (p->s.f && !fseek(p->s.f, e->at, SEEK_SET) && fread(h, 1, 30, p->s.f) == 30 && le32(h) == 0x04034b50 && !fseek(p->s.f, le16(h + 26) + le16(h + 28), SEEK_CUR)) {
        p->s.left = e->packed; p->s.packed = e->method == 8; if ((!p->s.packed || inflateInit2(&p->s.z, -15) == Z_OK) && inflateInit(&p->z) == Z_OK) { px = rows(p, e, &w, &hh); inflateEnd(&p->z); } if (p->s.packed) inflateEnd(&p->s.z);
    }
    if (p->s.f) fclose(p->s.f); free(p); if (!px) return 0;
    uint32_t n = 0, size = 0; for (uint32_t a = w, b = hh; ; a /= 2, b /= 2) { n++; size += ((a + 3) / 4) * ((b + 3) / 4) * 16; if (a <= 4 || b <= 4) break; }
    if (!(out = malloc(size))) { free(px); return 0; }
    uint8_t *o = out; uint32_t a = w, b = hh;
    for (uint32_t l = 0; l < n; l++) {
        for (uint32_t y = 0; y < b; y += 4) for (uint32_t x = 0; x < a; x += 4, o += 16) { uint8_t q[64]; for (int i = 0; i < 16; i++) memcpy(q + 4 * i, px + ((y + i / 4) * a + x + i % 4) * 4, 4); block(q, o); }
        if (l + 1 == n) break;
        for (uint32_t y = 0; y < b / 2; y++) for (uint32_t x = 0; x < a / 2; x++) { const uint8_t *q[4] = { px + (2 * y * a + 2 * x) * 4, px + (2 * y * a + 2 * x + 1) * 4, px + ((2 * y + 1) * a + 2 * x) * 4, px + ((2 * y + 1) * a + 2 * x + 1) * 4 }; uint32_t s[4] = { 0 }, k = 0; for (int i = 0; i < 4; i++) { uint32_t m = q[i][3] + 1; k += m; for (int c = 0; c < 3; c++) s[c] += q[i][c] * m; s[3] += q[i][3]; } uint8_t *t = px + (y * (a / 2) + x) * 4; for (int c = 0; c < 3; c++) t[c] = (s[c] + k / 2) / k; t[3] = (s[3] + 2) / 4; }
        a /= 2; b /= 2;
    }
    free(px); *ow = w; *oh = hh; *levels = n; *bytes = size; return out;
}

#ifndef TEX_CHECK
// ---- on the console: one picture after another is made or read by a thread of its own, the game's own is drawn until then
enum { MOST = 72 << 20, SPARE = 20 << 20, MAGIC = 0x48445431 };
typedef struct { void *mem; uint32_t offset, w, h, levels, bytes, drawn, again; uint8_t asked, useless; } Hd;
static Hd *hd; static uint32_t frame, total, there, made; static sys_lwmutex_t M; static sys_lwcond_t C;
static int queue[64], nq, busy = -1; static struct { int id; uint8_t *data; uint32_t w, h, levels, bytes; } got; static struct { void *p; uint32_t when; } old[64]; static int nold;
static void worker(void *arg) {
    (void)arg;
    for (;;) {
        sysLwMutexLock(&M, 0); while (!nq || got.id >= 0) sysLwCondWait(&C, 0); int id = queue[0]; nq--; memmove(queue, queue + 1, nq * sizeof *queue); busy = id; sysLwMutexUnlock(&M);
        char path[220]; snprintf(path, sizeof path, "%s/ready/%08x%08x_%u.tex", folder, (u32)(list[id].hash >> 32), (u32)list[id].hash, list[id].fmt); uint32_t v[6] = { 0 }; uint8_t *d = 0; FILE *f = fopen(path, "rb");
        if (f) { if (fread(v, 4, 6, f) == 6 && v[0] == MAGIC && v[5] == list[id].packed && v[4] < (4u << 20) && (d = memalign(128, v[4])) && fread(d, 1, v[4], f) != v[4]) { free(d); d = 0; } fclose(f); }
        if (!d && (d = hd_make(id, &v[1], &v[2], &v[3], &v[4]))) {
            made++; v[0] = MAGIC; v[5] = list[id].packed; char part[230]; snprintf(part, sizeof part, "%s.part", path); f = fopen(part, "wb"); int ok = f && fwrite(v, 4, 6, f) == 6 && fwrite(d, 1, v[4], f) == v[4]; if (f && fclose(f)) ok = 0; if (!ok || rename(part, path)) remove(part);
        }
        sysLwMutexLock(&M, 0); got.data = d; got.w = v[1]; got.h = v[2]; got.levels = v[3]; got.bytes = v[4]; got.id = id; busy = -1; sysLwMutexUnlock(&M);
    }
}
void hd_start(void) {
    got.id = -1; int n = hd_open("/dev_hdd0/game/SM3LPS301/USRDIR/textures"); if (!n || !(hd = calloc(n, sizeof *hd))) return; k_log("HD textures: %d pictures in %d packs", n, nzips);
    char p[180]; snprintf(p, sizeof p, "%s/ready", folder); mkdir(p, 0777); sys_lwmutex_attr_t a; memset(&a, 0, sizeof a); a.attr_protocol = SYS_LWMUTEX_ATTR_PROTOCOL; a.attr_recursive = SYS_LWMUTEX_ATTR_RECURSIVE; a.name[0] = 'H'; sysLwMutexCreate(&M, &a);
    sys_lwcond_attr_t c; memset(&c, 0, sizeof c); c.name[0] = 'h'; sysLwCondCreate(&C, &M, &c); k_host_thread(worker, 0, 1800, 0x10000, "HD textures");
}
int hd_have(void) { return hd != 0; }
int hd_find(uint32_t va, uint32_t bytes, uint32_t w, uint32_t h, uint32_t fmt) { return hd ? hd_look(hd_hash(va, bytes), w, h, fmt) : -1; }
static void drop(Hd *e) { if (nold < 64) { old[nold].p = e->mem; old[nold++].when = frame; } else { rsx_finish(); rsx_free(e->mem); } e->mem = 0; there--; total -= e->bytes; e->again = frame + 300; }
int hd_view(int id, HdView *v) {
    Hd *e = &hd[id]; e->drawn = frame; if (e->mem) { *v = (HdView){ e->offset, e->w, e->h, e->levels }; return 1; }
    if (e->asked || e->useless || (int)(frame - e->again) < 0) return 0;
    sysLwMutexLock(&M, 0); if (nq < 64) { queue[nq++] = id; e->asked = 1; sysLwCondSignal(&C); } sysLwMutexUnlock(&M); return 0;
}
int hd_drop(void) { int any = 0; if (hd) for (int i = 0; i < nlist; i++) if (hd[i].mem && frame - hd[i].drawn > 1) { drop(&hd[i]); any = 1; } if (any || nold) { rsx_finish(); for (int i = 0; i < nold; i++) if (old[i].when != frame || any) rsx_free(old[i].p); nold = 0; any = 1; } return any; }
void hd_tick(uint32_t now) {
    frame = now; if (!hd) return; int n = 0; for (int i = 0; i < nold; i++) if (frame - old[i].when > 3) rsx_free(old[i].p); else old[n++] = old[i]; nold = n;
    sysLwMutexLock(&M, 0); int id = got.id; sysLwMutexUnlock(&M); if (id < 0) return;
    Hd *e = &hd[id]; e->asked = 0;
    if (!got.data) e->useless = 1;
    else {
        for (int i = 0; total + got.bytes > MOST && i < nlist; i++) if (hd[i].mem && frame - hd[i].drawn > 60) drop(&hd[i]);
        uint32_t o; void *spare = total + got.bytes > MOST ? 0 : rsx_alloc(got.bytes + SPARE, &o); if (spare) { rsx_free(spare); e->mem = rsx_alloc(got.bytes, &e->offset); }
        if (e->mem) { memcpy(e->mem, got.data, got.bytes); e->w = got.w; e->h = got.h; e->levels = got.levels; e->bytes = got.bytes; total += got.bytes; there++; } else e->again = frame + 300;
        free(got.data); got.data = 0;
    }
    sysLwMutexLock(&M, 0); got.id = -1; sysLwCondSignal(&C); sysLwMutexUnlock(&M);
}
void hd_status(void) { if (hd) k_log("HD textures: %u there, %u KB, %u made now", there, total >> 10, made); }
#endif
