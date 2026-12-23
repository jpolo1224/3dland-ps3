// Runs an RSX vertex program on the Mac, from its words alone.
#include <math.h>
typedef struct { float in[16][4], out[16][4], t[48][4], cc[4]; const float (*c)[4]; int a[4]; } RVp;
static int rvp_run(RVp *s, const uint32_t (*w)[4], int n) {
    for (int i = 0; i < n; i++) {
        const uint32_t *d = w[i]; float v[3][4], r[4] = { 0 }; int vec = d[1] >> 22 & 31, sca = d[1] >> 27, in = d[1] >> 8 & 15, k = d[1] >> 12 & 1023;
        if (d[3] & 2) k += s->a[d[0] & 3];
        uint32_t q[3] = { d[2] >> 23 | (d[1] & 255) << 9, d[2] >> 6 & 0x1FFFF, d[3] >> 21 | (d[2] & 63) << 11 };
        for (int j = 0; j < 3; j++) { static const float ones[4] = { 1, 1, 1, 1 }; int ty = q[j] & 3; const float *p = ty == 1 ? s->t[q[j] >> 2 & 63] : ty == 2 ? s->in[in] : k < 0 || (k >= 96 && (d[3] & 2)) ? ones : s->c[k];
            for (int c = 0; c < 4; c++) { v[j][c] = p[q[j] >> (14 - 2 * c) & 3]; if (q[j] >> 16 & 1) v[j][c] = -v[j][c]; } }
        float *a = v[0], *b = v[1], *e = v[2];
#define ML(x, y) ((x) == 0 || (y) == 0 ? 0.f : (x) * (y))
#define EACH(x) for (int c = 0; c < 4; c++) r[c] = (x)
        float dot = ML(a[0], b[0]) + ML(a[1], b[1]); dot += ML(a[2], b[2]);
        switch (vec) {
        case 0: break; case 1: EACH(a[c]); break; case 2: EACH(ML(a[c], b[c])); break; case 3: EACH(a[c] + e[c]); break; case 4: EACH(ML(a[c], b[c]) + e[c]); break;
        case 5: EACH(dot); break; case 6: EACH(dot + b[3]); break; case 7: EACH(dot + ML(a[3], b[3])); break; case 9: EACH(a[c] < b[c] ? a[c] : b[c]); break; case 10: EACH(a[c] > b[c] ? a[c] : b[c]); break;
        case 11: EACH(a[c] < b[c]); break; case 12: EACH(a[c] >= b[c]); break; case 13: case 15: EACH(floorf(a[c])); break; case 16: EACH(a[c] == b[c]); break; case 18: EACH(a[c] > b[c]); break; case 19: EACH(a[c] <= b[c]); break; case 20: EACH(a[c] != b[c]); break;
        default: return 0;
        }
        switch (sca) { case 0: break; case 2: EACH(1 / e[0]); break; case 4: EACH(1 / sqrtf(e[0])); break; case 13: EACH(log2f(e[0])); break; case 14: EACH(exp2f(e[0])); break; default: return 0; }
        int m = sca ? d[3] >> 17 & 15 : d[3] >> 13 & 15, pass = 0;
        for (int c = 0; c < 4; c++) { float f = s->cc[d[0] >> (8 - 2 * c) & 3]; int cond = d[0] >> 10 & 7; if (!(d[0] >> 13 & 1) || (f < 0 ? cond & 1 : f == 0 ? cond >> 1 & 1 : cond >> 2 & 1)) pass |= 8 >> c; }
        m &= pass; int to = sca ? d[3] >> 7 & 63 : d[0] >> 15 & 63;
        for (int c = 0; c < 4; c++) if (m >> (3 - c) & 1) {
            if (vec == 13) s->a[c] = (int)r[c]; else if (to < 48) s->t[to][c] = r[c];
            if (d[0] >> 14 & 1) s->cc[c] = r[c];
            if (d[0] >> 30 & 1) s->out[d[3] >> 2 & 31 & 15][c] = r[c];
        }
        if (d[3] & 1) return i == n - 1;
    }
    return 0;
}
