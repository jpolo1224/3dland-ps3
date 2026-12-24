// After 3DNewLand's native/runtime/frame_interp.c (GPL-3.0-or-later), whose rules these are: what is the same thing in two
// frames, what moves, and what jumps and is better left alone. Plain C, tried on the Mac with kept pictures.
#include "interp.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>
#include "four.h"
static inline V4 size_of(V4 v) { const I4 rest = { 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff }; return (V4)((I4)v & rest); }
static inline V4 more(V4 a, V4 b) { return pick(b > a, b, a); }
static inline V4 peak(V4 v) { v = more(v, TURN(v, 8)); return more(v, TURN(v, 4)); }        // the largest of the four, in each
static inline V4 sum(V4 v) { v = v + TURN(v, 8); return v + TURN(v, 4); }
static inline I4 whole4(V4 v) { const V4 m = ALL(12582912.f); return (v + m) - m == v; }
// The library's fmaxf, isfinite and rintf hand each number over by way of memory, some 250 cycles a call on a PS3, and these
// are asked for every number of every draw. The same answers from the float registers alone
static inline float maxf(float a, float b) { return b > a ? b : a; }
static inline double maxd(double a, double b) { return b > a ? b : a; }
static inline int real(float x) { return fabsf(x) <= FLT_MAX; }
static inline int reald(double x) { return fabs(x) <= DBL_MAX; }
static inline int whole(float x) { return (x + 12582912.f) - 12582912.f == x; }     // for less than four million
static inline V4 off(V4 a, V4 b) { const I4 rest = { 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff }; return (V4)((I4)(a - b) & rest); }
static inline float all4(V4 v) { float f[4] __attribute__((aligned(16))); *(V4 *)f = v; return f[0] + f[1] + f[2] + f[3]; }
typedef struct { double m[3][4]; } Aff;
typedef struct { int draw, slot, from, moved; float move[3]; } Part;
typedef struct { union { float d; uint32_t bits; }; uint16_t i, k; } Pair;
enum { CAM = 3, PLACE = 25, SECOND = 90, STEP = 9, ROW = 8, PARTS = 1024, PAIRS = 24576 };
typedef struct { IDraw d[INTERP_MOST]; int n, nparts, ok, back_ok; Part p[PARTS]; Aff back; } Frame;
static Frame *now, *was; static Pair *pairs, *spare; static uint8_t *used; static int npairs, have; static Aff cam; static int cam_ok, cam_smooth;
int interp_open(void) { if (now) return 1; now = memalign(16, sizeof(Frame)); was = memalign(16, sizeof(Frame)); if (now) memset(now, 0, sizeof(Frame)); if (was) memset(was, 0, sizeof(Frame)); pairs = malloc(PAIRS * sizeof(Pair)); spare = malloc(PAIRS * sizeof(Pair)); used = malloc(PARTS); return now && was && pairs && spare && used; }
void interp_start(void) { now->n = now->nparts = now->ok = now->back_ok = 0; }
void interp_forget(void) { have = 0; }
IDraw *interp_new(void) { if (now->n == INTERP_MOST) return 0; return &now->d[now->n++]; }
void interp_undo(void) { if (now->n) now->n--; }
static uint32_t here[INTERP_MOST], there[INTERP_MOST];     // the draws' hashes, this frame's and the last one's: a draw is large, these stay near
// The nearest first. They are put in with i and k rising, and that is kept among those that are as near; none is below 0, so
// a distance's bits are in the order of the distances. The library's qsort calls a function for each two it compares
static void in_order(void) {
    int n = npairs; if (n <= 24) { for (int c = 1; c < n; c++) { Pair p = pairs[c]; int b = c - 1; while (b >= 0 && pairs[b].bits > p.bits) { pairs[b + 1] = pairs[b]; b--; } pairs[b + 1] = p; } return; }
    static uint32_t at[4][256]; memset(at, 0, sizeof at); for (int c = 0; c < n; c++) { uint32_t b = pairs[c].bits; at[0][b & 255]++; at[1][b >> 8 & 255]++; at[2][b >> 16 & 255]++; at[3][b >> 24]++; }
#define PASS(q, digit) if (at[q][(pairs[0].bits >> digit) & 255] != (uint32_t)n) { uint32_t to = 0; for (int v = 0; v < 256; v++) { uint32_t m = at[q][v]; at[q][v] = to; to += m; } for (int c = 0; c < n; c++) spare[at[q][pairs[c].bits >> digit & 255]++] = pairs[c]; Pair *t = pairs; pairs = spare; spare = t; }
    PASS(0, 0) PASS(1, 8) PASS(2, 16) PASS(3, 24)
#undef PASS
}
static void add(int i, int k, float d) { if (npairs < PAIRS) pairs[npairs++] = (Pair){ { d }, i, k }; }
static float apart(const IDraw *a, const IDraw *b) {       // over what either set for itself
    const V4 *x = (const V4 *)a->cf, *y = (const V4 *)b->cf; V4 s = { 0 }; uint32_t own[3], any = 0; for (int w = 0; w < 3; w++) any |= own[w] = a->own[w] | b->own[w];
    if (!any) { V4 t = { 0 }, u = { 0 }, v = { 0 }; for (int r = 0; r < 96; r += 4) { s += off(x[r], y[r]); t += off(x[r + 1], y[r + 1]); u += off(x[r + 2], y[r + 2]); v += off(x[r + 3], y[r + 3]); } return all4((s + t) + (u + v)); }
    for (int w = 0; w < 3; w++) for (uint32_t m = own[w]; m; m &= m - 1) { int r = w * 32 + __builtin_ctz(m); s += off(x[r], y[r]); }
    return all4(s);
}

// ---- the camera: the change most of the draws that can only be each other agree on
static int change_of(const float (*t)[4], const float (*f)[4], Aff *d) {       // d x f = t
    double m[3][3], inv[3][3], size = 0; for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) { m[r][c] = f[r][c]; size += fabs(m[r][c]); }
    double a = m[1][1] * m[2][2] - m[1][2] * m[2][1], b = m[1][2] * m[2][0] - m[1][0] * m[2][2], c = m[1][0] * m[2][1] - m[1][1] * m[2][0], det = m[0][0] * a + m[0][1] * b + m[0][2] * c;
    if (!reald(det) || !(fabs(det) > 1e-9 * size * size * size)) return 0;
    inv[0][0] = a / det; inv[1][0] = b / det; inv[2][0] = c / det;
    inv[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / det; inv[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / det; inv[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / det;
    inv[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / det; inv[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / det; inv[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / det;
    for (int r = 0; r < 3; r++) {
        double moved = t[r][3];
        for (int k = 0; k < 3; k++) { d->m[r][k] = t[r][0] * inv[0][k] + t[r][1] * inv[1][k] + t[r][2] * inv[2][k]; moved -= d->m[r][k] * f[k][3]; }
        d->m[r][3] = moved; for (int k = 0; k < 4; k++) if (!reald(d->m[r][k])) return 0;
    }
    return 1;
}
static int same_change(const Aff *a, const Aff *b) { for (int r = 0; r < 3; r++) { for (int c = 0; c < 3; c++) if (fabs(a->m[r][c] - b->m[r][c]) > 2e-3) return 0; if (fabs(a->m[r][3] - b->m[r][3]) > 4) return 0; } return 1; }
static int axes(const float (*c)[4], double ax[3][3]) {
    for (int k = 0; k < 3; k++) { double l = 0; for (int r = 0; r < 3; r++) { ax[r][k] = c[r][k]; l += ax[r][k] * ax[r][k]; } l = sqrt(l); if (!(l > 1e-12) || !reald(l)) return 0; for (int r = 0; r < 3; r++) ax[r][k] /= l; }
    return 1;
}
static double off_axes(const float (*c)[4], double (*to)[3]) { double ax[3][3], off = 0; if (!axes(c, ax)) return 1; for (int r = 0; r < 3; r++) for (int k = 0; k < 3; k++) off = maxd(off, fabs(ax[r][k] - to[r][k])); return off; }
static void find_camera(Frame *n, const Frame *p) {
    static Aff votes[48]; int who[48], nv = 0, best = -1, most = 0; cam_ok = cam_smooth = n->back_ok = 0;
    for (int i = 0; i < n->n; i++) n->d[i].cam_here = n->d[i].cam_second = 0;
    for (int i = 0; i < n->n && nv < 48; i++) {
        const IDraw *d = &n->d[i]; if (d->alike != 1 || !d->depth) continue;
        for (int k = 0; k < p->n; k++) { if (there[k] != d->hash) continue; const IDraw *e = &p->d[k]; if (e->alike == 1 && e->depth && change_of(&d->cf[CAM], &e->cf[CAM], &votes[nv])) who[nv++] = i; break; }
    }
    for (int a = 0; a < nv; a++) { int c = 0; for (int b = 0; b < nv; b++) c += same_change(&votes[a], &votes[b]); if (c > most) { most = c; best = a; } }
    if (best < 0 || most < 4 || most * 3 < nv) return;
    cam = votes[best]; cam_ok = 1; double turn = (cam.m[0][0] + cam.m[1][1] + cam.m[2][2] - 1) * .5, to[3][3];
    cam_smooth = turn > .94 && fabs(cam.m[0][3]) + fabs(cam.m[1][3]) + fabs(cam.m[2][3]) < 600;     // it moves, it does not cut
    if (!cam_smooth || !axes(&n->d[who[best]].cf[CAM], to)) return;
    for (int r = 0; r < 3; r++) { n->back.m[r][3] = 0; for (int c = 0; c < 3; c++) { n->back.m[r][c] = cam.m[c][r]; n->back.m[r][3] -= cam.m[c][r] * cam.m[c][3]; } }
    n->back_ok = 1;
    for (int i = 0; i < n->n; i++) if (n->d[i].depth) { n->d[i].cam_second = off_axes(&n->d[i].cf[SECOND], to) < 2e-3; n->d[i].cam_here = off_axes(&n->d[i].cf[CAM], to) < 2e-3; }
}
static void moved_row(const float (*from)[4], int r, double out[4]) { for (int c = 0; c < 4; c++) out[c] = cam.m[r][0] * from[0][c] + cam.m[r][1] * from[1][c] + cam.m[r][2] * from[2][c]; out[3] += cam.m[r][3]; }
static float world_apart(const IDraw *a, const IDraw *b) {
    double s = 0; for (int r = 0; r < 3; r++) { double q[4]; moved_row(&b->cf[CAM], r, q); s += fabs(a->cf[CAM + r][3] - q[3]); }
    if (a->placed || b->placed) for (int r = PLACE; r < PLACE + 3; r++) s += fabsf(a->cf[r][3] - b->cf[r][3]);
    return reald(s) ? (float)s : 1e9f;
}
static float pair_apart(const IDraw *a, const IDraw *b) { float own = apart(a, b); return !cam_ok || !a->cam_here || !b->cam_here ? own : world_apart(a, b) + (own < 4000 ? own : 4000) * 1e-3f; }

// ---- the effects' particles, up to eight quads a draw, nine vectors each: paired one by one
static int particles(const IDraw *d) {
    uint32_t cnt = d->key[3]; if (d->key[0] || !d->depth || !d->key[4] || !cnt || cnt % 6 || cnt > 54 || !(d->own[0] >> ROW & 1)) return 0;
    int q = cnt / 6;
    for (int s = 0; s < q; s++) {
        const float (*v)[4] = &d->cf[ROW + STEP * s];
        if (!(v[0][3] >= 0 && v[0][3] < 96 && whole(v[0][3])) || !real(v[0][0]) || !real(v[0][1]) || !real(v[0][2])) return 0;
        if (!(v[1][1] >= 0 && v[1][1] <= 1.001f) || !(v[1][2] >= 0 && v[1][2] < 1e5f) || !(v[1][3] >= 0 && v[1][3] < 1e5f) || !(fabsf(v[2][2]) <= 16 && fabsf(v[2][3]) <= 16)) return 0;
        for (int r = 3; r < 6; r++) if (!(fabsf(v[r][0]) <= 1.01f && fabsf(v[r][1]) <= 1.01f && fabsf(v[r][2]) <= 1.01f)) return 0;
    }
    return q;
}
static const float (*rows(const Frame *f, const Part *q))[4] { return &f->d[q->draw].cf[ROW + STEP * q->slot]; }
static float part_apart(const float (*a)[4], const float (*b)[4], const Part *q) {
    float dx = a[0][0] - b[0][0], dy = a[0][1] - b[0][1], dz = a[0][2] - b[0][2], d = sqrtf(dx * dx + dy * dy + dz * dz), most = 80;
    if (q->moved) { float x = dx - q->move[0], y = dy - q->move[1], z = dz - q->move[2]; d = sqrtf(x * x + y * y + z * z); most = 30 + sqrtf(q->move[0] * q->move[0] + q->move[1] * q->move[1] + q->move[2] * q->move[2]); }
    if (!(d < most)) return -1;
    float sa = a[1][2] + a[1][3], sb = b[1][2] + b[1][3]; d += 30 * fabsf(a[1][1] - b[1][1]) + 40 * fabsf(sa - sb) / (maxf(sa, sb) + 1e-3f);
    for (int r = 3; r < 6; r++) d += 10 * fabsf(a[r][3] - b[r][3]) + 3 * (fabsf(a[r][0] - b[r][0]) + fabsf(a[r][1] - b[r][1]) + fabsf(a[r][2] - b[r][2]));
    return d;
}
static void find_particles(Frame *n) { n->nparts = 0; for (int i = 0; i < n->n; i++) { IDraw *d = &n->d[i]; d->part0 = n->nparts; int q = particles(d); if (n->nparts + q > PARTS) q = 0; d->parts = q; for (int s = 0; s < q; s++) n->p[n->nparts++] = (Part){ i, s, -1, 0, { 0 } }; } }
static void match_particles(Frame *n, const Frame *p) {
    static struct { uint32_t key; float x, go, far, farther; } last[PARTS];      // all that most of the pairs are asked for
    memset(used, 0, PARTS); npairs = 0; if (!n->nparts) return;
    for (int k = 0; k < p->nparts; k++) { const float *go = p->p[k].move, far = 80 + 2 * fabsf(go[0]); last[k].key = p->d[p->p[k].draw].key[4]; last[k].x = rows(p, &p->p[k])[0][0]; last[k].go = go[0]; last[k].far = far; last[k].farther = far + fabsf(go[1]) + fabsf(go[2]); }
    for (int i = 0; i < n->nparts; i++) {
        const float (*a)[4] = rows(n, &n->p[i]); float x = a[0][0]; uint32_t key = n->d[n->p[i].draw].key[4];
        for (int k = 0; k < p->nparts; k++) {
            if (key != last[k].key || (fabsf(x - last[k].x) > last[k].far && fabsf(x - last[k].x - last[k].go) > last[k].farther)) continue;
            float d = part_apart(a, rows(p, &p->p[k]), &p->p[k]); if (d >= 0) add(i, k, d);
        }
    }
    in_order();
    for (int c = 0; c < npairs; c++) { Part *q = &n->p[pairs[c].i]; int k = pairs[c].k; if (q->from >= 0 || used[k]) continue; const float (*a)[4] = rows(n, q), (*b)[4] = rows(p, &p->p[k]); q->from = k; used[k] = 1; q->moved = 1; for (int x = 0; x < 3; x++) q->move[x] = a[0][x] - b[0][x]; }
}

// ---- which draw was which
static void take_pairs(Frame *n) { in_order(); for (int c = 0; c < npairs; c++) if (n->d[pairs[c].i].match < 0 && !used[pairs[c].k]) { n->d[pairs[c].i].match = pairs[c].k; used[pairs[c].k] = 1; } }
static void lone_ones(Frame *n, const Frame *p) {       // a pair far out of line with the others of its kind is none
    static float dist[INTERP_MOST]; for (int i = 0; i < n->n; i++) dist[i] = n->d[i].match >= 0 ? apart(&n->d[i], &p->d[n->d[i].match]) : -1;
    for (int i = 0; i < n->n; i++) {
        IDraw *d = &n->d[i]; if (d->match < 0 || !(dist[i] > 1)) continue; const IDraw *m = &p->d[d->match];
        if (cam_ok && d->cam_here && m->cam_here) { if (d->alike > 1 && world_apart(d, m) > 250) { d->match = -1; dist[i] = -1; } continue; }
        int with[64], no = 0; if (d->alike > 1) for (int k = 0; k < n->n && no < 64; k++) if (k != i && n->d[k].match >= 0 && n->d[k].hash == d->hash) with[no++] = k;
        if (!no) continue;
        uint32_t mask[3]; for (int w = 0; w < 3; w++) { mask[w] = d->own[w] & m->own[w]; for (int a = 0; a < no; a++) mask[w] &= n->d[with[a]].own[w] & p->d[n->d[with[a]].match].own[w]; }
        if (!(mask[0] | mask[1] | mask[2])) continue;
        float o[64], di = 0; for (int r = 0; r < 96; r++) if (mask[r >> 5] >> (r & 31) & 1) di += fabsf(d->cf[r][3] - m->cf[r][3]);
        if (!(di > 1)) continue;
        for (int a = 0; a < no; a++) { const IDraw *x = &n->d[with[a]], *y = &p->d[x->match]; float s = 0; for (int r = 0; r < 96; r++) if (mask[r >> 5] >> (r & 31) & 1) s += fabsf(x->cf[r][3] - y->cf[r][3]); int b = a - 1; while (b >= 0 && o[b] > s) { o[b + 1] = o[b]; b--; } o[b + 1] = s; }
        if (di > 4 * o[(no - 1) / 2]) { d->match = -1; dist[i] = -1; }
    }
}
// What a draw's constants moved since the frame before. Most of them did not: those are only looked at here, and not written
static void changes(IDraw *d, const float (*a)[4]) {
    const V4 *x = (const V4 *)d->cf, *y = (const V4 *)a; V4 *to = (V4 *)d->change; int n = 0, from = -1; memset(d->went, 0, sizeof d->went);
    for (int r = 0; r < 96; r += 4) {
        const I4 *p = (const I4 *)&x[r], *q = (const I4 *)&y[r];
        if (!any((p[0] ^ q[0]) | (p[1] ^ q[1]) | (p[2] ^ q[2]) | (p[3] ^ q[3]))) { if (from >= 0) { d->run[n][0] = from; d->run[n++][1] = r; from = -1; } continue; }
        for (int k = r; k < r + 4; k++) if (any((I4)x[k] ^ (I4)y[k])) { to[k] = x[k] - y[k]; d->went[k] = 1; if (from < 0) from = k; } else if (from >= 0) { d->run[n][0] = from; d->run[n++][1] = k; from = -1; }
    }
    if (from >= 0) { d->run[n][0] = from; d->run[n++][1] = 96; } d->nruns = n; d->has_change = 1;
}
static void alike(Frame *n) {          // how many draws of a kind there are, which of them each one is, and whether any of them is put in its place
    static int16_t first[256], next[INTERP_MOST], leader[INTERP_MOST], many[INTERP_MOST]; static uint8_t placed[INTERP_MOST]; memset(first, 0xff, sizeof first);
    for (int i = 0; i < n->n; i++) {
        uint32_t h = here[i], b = (h ^ h >> 13) & 255; int g = first[b]; while (g >= 0 && here[g] != h) g = next[g];
        if (g < 0) { g = i; next[i] = first[b]; first[b] = i; many[i] = 0; placed[i] = 0; }
        leader[i] = g; n->d[i].nth = many[g]++; placed[g] |= (n->d[i].own[0] & 7u << PLACE) != 0;
    }
    for (int i = 0; i < n->n; i++) { n->d[i].alike = many[leader[i]]; n->d[i].placed = placed[leader[i]]; }
}
int interp_match(void) {
    Frame *n = now; const Frame *p = was; for (int i = 0; i < n->n; i++) { IDraw *d = &n->d[i]; __builtin_prefetch(d + 2); uint32_t h = 2166136261u; for (int k = 0; k < 6; k++) h = (h ^ d->key[k]) * 16777619u; here[i] = d->hash = h; d->match = -1; d->has_change = d->cam_row = d->nruns = 0; }
    for (int k = 0; k < p->n; k++) there[k] = p->d[k].hash;
    alike(n);
    find_particles(n); cam_ok = cam_smooth = 0; int ok = have && p->n;
    if (ok) {
        match_particles(n, p); find_camera(n, p); memset(used, 0, PARTS); npairs = 0;
        for (int i = 0, j = 0; i < n->n; i++) {
            const IDraw *d = &n->d[i]; int best = -1; float least = 0;
            for (int k = j > 32 ? j - 32 : 0; k < p->n && k < j + 64; k++) {
                if (here[i] != there[k]) continue; const IDraw *e = &p->d[k]; if (memcmp(d->key, e->key, sizeof d->key)) continue;
                if (!d->depth && d->alike == e->alike && d->nth != e->nth) continue;       // the interface's pieces keep their order
                float s = pair_apart(d, e); add(i, k, s); if (best < 0 || s < least) { best = k; least = s; if (s == 0) break; }
            }
            if (best >= j) j = best + 1;
        }
        take_pairs(n); npairs = 0;                      // then those of the same mesh, whatever part of it
        static int16_t left[INTERP_MOST]; int nleft = 0; for (int k = 0; k < p->n; k++) if (!used[k]) left[nleft++] = k;
        for (int i = 0; i < n->n; i++) if (n->d[i].match < 0) { const uint32_t *a = n->d[i].key; for (int c = 0; c < nleft; c++) { int k = left[c]; const uint32_t *b = p->d[k].key; if (a[0] == b[0] && a[1] == b[1] && a[4] == b[4] && a[5] == b[5]) add(i, k, pair_apart(&n->d[i], &p->d[k])); } }
        take_pairs(n); lone_ones(n, p);
        for (int i = 0; i < n->n; i++) {
            IDraw *d = &n->d[i]; if (d->match < 0) continue; const float (*a)[4] = p->d[d->match].cf;
            if (i + 1 < n->n && d[1].match >= 0) { const char *x = (const char *)d[1].cf, *y = (const char *)p->d[d[1].match].cf; for (int k = 0; k < 1536; k += 128) { __builtin_prefetch(x + k); __builtin_prefetch(y + k); } }
            changes(d, a);
            if (!cam_smooth || !d->cam_here) continue;
            int as = 1; for (int r = 0; r < 3 && as; r++) { double q[4], off = 0, size = 0; moved_row(&a[CAM], r, q); for (int c = 0; c < 3; c++) { off += fabs(d->cf[CAM + r][c] - q[c]); size += fabs(q[c]); } as = off <= .02 * size + 1e-9 && fabs(d->cf[CAM + r][3] - q[3]) < 100; }
            d->cam_row = as;
        }
    }
    now = (Frame *)p; was = n; have = 1; return ok;     // from here on `was` is this frame, `now` the one before it
}

// ---- half way
static void camera_rows(const float (*at)[4], float (*out)[4]) { const Aff *b = &was->back; for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) { double q = b->m[r][0] * at[0][c] + b->m[r][1] * at[1][c] + b->m[r][2] * at[2][c]; if (c == 3) q += b->m[r][3]; out[r][c] = (float)(at[r][c] + (q - at[r][c]) * .5); } }
static void camera_only(const IDraw *d, float (*o)[4]) { if (!was->back_ok) return; if (d->cam_here) camera_rows(&d->cf[CAM], &o[CAM]); if (d->cam_second) camera_rows(&d->cf[SECOND], &o[SECOND]); }
static float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void middle_particles(const IDraw *d, float (*to)[4]) {
    camera_only(d, to);
    for (int s = 0; s < d->parts; s++) {
        const Part *q = &was->p[d->part0 + s]; if (q->from < 0) continue; const float (*a)[4] = rows(now, &now->p[q->from]), (*b)[4] = &d->cf[ROW + STEP * s]; float (*o)[4] = &to[ROW + STEP * s];
        for (int c = 0; c < 3; c++) { o[0][c] = (a[0][c] + b[0][c]) * .5f; o[1][c + 1] = (a[1][c + 1] + b[1][c + 1]) * .5f; }
        if (a[2][2] == b[2][2] && a[2][3] == b[2][3] && fabsf(a[2][0] - b[2][0]) < .1f * fabsf(b[2][2]) && fabsf(a[2][1] - b[2][1]) < .1f * fabsf(b[2][3])) for (int c = 0; c < 2; c++) o[2][c] = (a[2][c] + b[2][c]) * .5f;
        int turn = 1; for (int r = 3; r < 6; r++) turn &= dot3(a[r], b[r]) >= .7f * sqrtf(dot3(a[r], a[r]) * dot3(b[r], b[r]));
        for (int r = 3; r < 6; r++) {
            o[r][3] = (a[r][3] + b[r][3]) * .5f; if (!turn) continue;
            for (int c = 0; c < 3; c++) o[r][c] = (a[r][c] + b[r][c]) * .5f;
            float l0 = sqrtf(dot3(b[r], b[r])), l1 = sqrtf(dot3(o[r], o[r])); if (l0 > 1e-4f && l1 > 1e-4f) for (int c = 0; c < 3; c++) o[r][c] *= l0 / l1;
        }
        int w = ROW + STEP * s + 6; if (b[0][3] != 0 && d->own[w >> 5] >> (w & 31) & 1 && a[6][3] == b[6][3] && dot3(a[6], b[6]) > .7f * sqrtf(dot3(a[6], a[6]) * dot3(b[6], b[6]))) for (int c = 0; c < 3; c++) o[6][c] = (a[6][c] + b[6][c]) * .5f;
    }
}
static inline int steps(V4 x, V4 y, V4 by, V4 most) { return !any(~((size_of(x) < most) & (size_of(y) < most) & whole4(x * by) & whole4(y * by))); }
void interp_middle(int i, float o[96][4]) {
    const IDraw *d = &was->d[i];
    if (i + 1 < was->n) {           // the next draw's numbers are on their way while this one is worked out
        const IDraw *e = d + 1; const char *x = (const char *)e->cf; __builtin_prefetch(e + 1); __builtin_prefetch((const char *)(e + 1) + 128); for (int k = 0; k < 1536; k += 128) __builtin_prefetch(x + k);
        if (e->match >= 0) { const IDraw *f = &now->d[e->match]; __builtin_prefetch(f->went); for (int q = 0; q < e->nruns; q++) for (int r = e->run[q][0]; r < e->run[q][1]; r += 8) { __builtin_prefetch(f->cf[r]); __builtin_prefetch(f->change[r]); } }
    }
    memcpy(o, d->cf, sizeof d->cf); if (d->still) return;
    if (d->parts && was->back_ok) { middle_particles(d, o); return; }
    if (d->match < 0) { camera_only(d, o); return; }
    const IDraw *m = &now->d[d->match]; const V4 *a = (const V4 *)m->cf, *b = (const V4 *)d->cf, *dp = m->has_change ? (const V4 *)m->change : 0; V4 *to = (V4 *)o;
    uint32_t cnt = d->key[3], quads = cnt % 6 == 0 ? cnt / 6 : 0;
    if (quads) {
        uint32_t places = 0, changed = 0; const V4 ten = ALL(10.f); const I4 last = { 0, 0, 0, -1 };
        for (int w = 0; w < 3; w++) { int r = w * 32; for (uint32_t own = d->own[w]; own; own >>= 1, r++) if (own & 1) { changed += d->went[r]; V4 v = b[r]; places += !any(~(((size_of(v) > ten) & ~last) | ((v == ALL(0.f)) & last))); } }
        if (places >= 1 && places * 2 >= quads) { camera_only(d, o); return; }       // a batch of things, sorted anew each frame
        if (quads >= 2 && quads <= 64 && !d->writes && !d->stencil && changed >= 3 * quads + 8) { camera_only(d, o); return; }
    }
    const V4 none = ALL(0.f), one = ALL(1.f), most = ALL(FLT_MAX);
    for (int q = 0; q < d->nruns; q++) {                // runs of constants that changed, side by side
        int r0 = d->run[q][0], r1 = d->run[q][1], jump; I4 broken = { 0 }, jumps = { 0 };
        for (int r = r0; r < r1; r++) {
            V4 x = a[r], y = b[r], ax = size_of(x), ay = size_of(y); broken |= ~((ax <= most) & (ay <= most));
            if ((d->cam_row && r >= CAM && r < CAM + 3) || (was->back_ok && d->cam_second && r >= SECOND && r < SECOND + 3)) continue;
            V4 dd = peak(more(none, size_of(x - y))), much = ALL(.4f) * (peak(more(none, more(ax, ay))) + one); I4 bad = dd > much;
            if (dp) { V4 go = m->went[r] ? dp[r] : none, e = peak(more(none, size_of(y - x - go))), pd = peak(more(none, size_of(go))); bad &= ~((e <= much) | (e <= ALL(.5f) * more(dd, pd))); }
            jumps -= bad;
        }
        if (any(broken)) jump = 1; else if (!any(jumps)) jump = 0; else if (!d->depth) jump = 1; else { int32_t n[4] __attribute__((aligned(16))); *(I4 *)n = jumps; jump = n[0] * 2 > r1 - r0; }
        if (!jump && r1 - r0 >= 6) {                    // a table whose rows moved along
            V4 in = none; for (int r = r0; r < r1; r++) in += off(a[r], b[r]); in = sum(in) * ALL(.25f);
            for (int s = -12; s <= 12 && !jump; s++) {
                if (!s || r0 + s < 0 || r1 + s > 96) continue;
                V4 far = none; int r = r0, near; do { int e = r + 4 < r1 ? r + 4 : r1; for (; r < e; r++) far += off(a[r + s], b[r]); near = any(sum(far) < in); } while (near && r < r1); jump = near;
            }
        }
        if (jump) { if ((r0 <= CAM && r1 > CAM + 2) || (r0 <= SECOND && r1 > SECOND + 2)) camera_only(d, o); continue; }
        for (int r = r0; r < r1; r++) {
            V4 x = a[r], y = b[r]; const I4 last = { 0, 0, 0, -1 }; if (steps(x, y, ALL(64.f), ALL(16.f)) || (!d->depth && steps(x, y, ALL(256.f), ALL(2.001f)))) continue;
            if (!any(~((x == y) | last))) {
                const float *u = m->cf[r], *v = d->cf[r]; if ((u[0] == 1 || u[1] == 1 || u[2] == 1) && u[0] + u[1] + u[2] == 1) { float moved = v[3] - u[3], before = dp && m->went[r] ? m->change[r][3] : 0; if (fabsf(v[3]) < 16 && fabsf(moved) > .03f && fabsf(moved - before) > .01f) continue; }     // a digit of a sheet
            }
            to[r] = (x + y) * ALL(.5f);
        }
    }
}
