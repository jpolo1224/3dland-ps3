// The 3DS's drawing on the RSX: its buffers, textures, state and draws. Programs come from vp.c and fp.c, textures from
// tex.c. The 3DS's screens stand on their side in its memory; here they are upright and as large as the television.
#include "g3.h"
#include "pica.h"
#include "rsx.h"
#include "vp.h"
#include "fp.h"
#include "tex.h"
#include "single.h"
#include "interp.h"
#include "four.h"
#include "settings.h"
#include "menu.h"
#include "hd.h"
#include "index.h"
#include <malloc.h>
#include <stdio.h>
#include <sys/systime.h>
#include <math.h>
#include <rsx/nv40.h>
enum { SCALE = 3 };      // of what is neither screen: shadows and the like
enum { STENCIL_ON = 0x328, STENCIL_MASK = 0x32C, STENCIL_TWO_SIDED = 0x348 };     // nv40.h has these two sides the wrong way round
static u32 seen[128][5]; static int nseen;
static int new_one(u32 a, u32 b, u32 c, u32 d, u32 e) {
    for (int i = 0; i < nseen; i++) if (seen[i][0] == a && seen[i][1] == b && seen[i][2] == c && seen[i][3] == d && seen[i][4] == e) return 0;
    if (nseen < 128) { u32 v[5] = { a, b, c, d, e }; memcpy(seen[nseen++], v, 20); return 1; }
    return 0;
}
#define R pica.reg
static u64 spent_marks, spent_match, spent_vertices, sent_bytes;
// where the drawing's own time goes, part by part
enum { S_READ, S_TARGET, S_PROGRAMS, S_TEXTURES, S_TABLES, S_SEND, S_VERTICES, S_KEEP, S_AGAIN, S_MIDDLE, S_COPIES, S_SHOW, S_FLAT, S_PARTS };
static u64 part_time[S_PARTS], part_from; static u32 part_now = S_READ, tables_sent;
static void into(u32 p) { u64 t = k_tb(); part_time[part_now] += t - part_from; part_from = t; part_now = p; }
static u32 frame, between, lists, draws, dropped, shows, textures, texture_bytes, decodes, slow; static int ready;
static inline u32 fbits(float f) { union { float f; u32 u; } x = { f }; return x.u; }
static u32 hash(const u32 *w, u32 n) { u32 h = 2166136261u; while (n--) h = (h ^ *w++) * 16777619u; return h ^ h >> 15; }

static void fixed_state(void);
// ---- registers, sent when they change
static u32 value[2048]; static u8 known[2048];
static void state(u32 reg, u32 v) { u32 i = reg >> 2; if (known[i] && value[i] == v) return; known[i] = 1; value[i] = v; rsx_reg(reg, v); }
static float sent[VPC_COUNT][4] __attribute__((aligned(16))); static u8 sent_known[VPC_COUNT];
static inline int same_four(const void *a, const void *b) { const u64 *x = a, *y = b; return !((x[0] ^ y[0]) | (x[1] ^ y[1])); }     // memcmp is a call
static void constants(u32 first, const float (*v)[4], u32 n) {
    for (u32 i = 0; i < n;) {
        if (n - i >= 4 && !(((uintptr_t)v | first) & 15) && !(i & 3)) {        // most are as they were: four of them at a time
            const I4 *a = (const I4 *)&sent[first + i], *b = (const I4 *)&v[i]; u32 had; memcpy(&had, &sent_known[first + i], 4);
            if (had == 0x01010101 && !any((a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]) | (a[3] ^ b[3]))) { i += 4; continue; }
        }
        if (sent_known[first + i] && same_four(sent[first + i], v[i])) { i++; continue; }
        u32 m = 0; while (m < 8 && i + m < n && !(sent_known[first + i + m] && same_four(sent[first + i + m], v[i + m]))) { memcpy(sent[first + i + m], v[i + m], 16); sent_known[first + i + m] = 1; m++; }
        rsx_cmd(NV40TCL_VP_UPLOAD_CONST_ID, 1 + m * 4); rsx_word(first + i); memcpy(rsx_at, v[i], m * 16); rsx_at += m * 4; i += m;
    }
}
static void viewport(const float v[8]) {
    int same = 1; for (int i = 0; i < 8; i++) { u32 r = (NV40TCL_VIEWPORT_OFFSET >> 2) + i; same &= known[r] && value[r] == fbits(v[i]); known[r] = 1; value[r] = fbits(v[i]); }
    if (same) return;
    rsx_cmd(NV40TCL_VIEWPORT_OFFSET, 8); memcpy(rsx_at, v, 32); rsx_at += 8;
}
static void scissor(int x, int y, int w, int h) { state(NV40TCL_SCISSOR_HORIZ, w << 16 | x); state(NV40TCL_SCISSOR_HORIZ + 4, h << 16 | y); }

// ---- programs
typedef struct { u32 (*w)[4]; u32 n, inputs, outputs, at, turn; int bad; } Vp;
enum { COPIES = 32 };      // of one program in graphics memory, each with the numbers it has; the last is the ring's
typedef struct { u32 *w; FpPatch *patch; u32 words, patches, regs, vary, last, next, turn, ids; u8 id[FPN_COUNT]; /* the numbers in it, each once */ int kill, bad; u32 mark[COPIES]; struct { Place at; float (*num)[4]; } made[COPIES + 1]; } Fp;
static u32 vp_used, vp_turn = 1, vp_turns = 1;
static void take_vp(Vp *v, const VpCode *c) { v->bad = c->why != 0; v->n = c->n; v->inputs = c->inputs; v->outputs = c->outputs; v->w = malloc(c->n * 16 + 16); memcpy(v->w, c->w, c->n * 16); }
static void take_fp(Fp *f, const FpCode *c) {
    f->bad = c->why != 0; f->words = c->n; f->patches = c->patches; f->regs = c->regs; f->vary = c->vary; f->kill = c->kill;
    f->w = malloc(c->n * 4 + 16); memcpy(f->w, c->w, c->n * 4); f->patch = malloc(c->patches * sizeof(FpPatch) + 4); memcpy(f->patch, c->patch, c->patches * sizeof(FpPatch)); memset(f->made, 0, sizeof f->made); f->last = f->next = f->turn = f->ids = 0;
    u8 in[FPN_COUNT] = { 0 }; for (u32 i = 0; i < f->patches; i++) { u32 id = f->patch[i].id; if (!in[id]) { in[id] = 1; f->id[f->ids++] = id; } }
}
static void use_vp(Vp *v) {
    if (v->turn != vp_turn) {
        if (vp_used + v->n > 512) { vp_used = 0; vp_turn = ++vp_turns; }
        rsx_reg(NV40TCL_VP_UPLOAD_FROM_ID, vp_used);
        for (u32 i = 0; i < v->n; i += 8) { u32 m = v->n - i < 8 ? v->n - i : 8; rsx_cmd(NV40TCL_VP_UPLOAD_INST(0), m * 4); memcpy(rsx_at, v->w[i], m * 16); rsx_at += m * 4; }
        v->at = vp_used; v->turn = vp_turn; vp_used += v->n;
    }
    state(NV40TCL_VP_START_FROM_ID, v->at); state(NV40TCL_VP_ATTRIB_EN, v->inputs); state(NV40TCL_VP_RESULT_EN, v->outputs);
}
static int same_numbers(const Fp *f, u32 at, const float (*num)[4]) {
    if (at == COPIES ? !f->turn || f->turn != rsx_turn : !rsx_program_kept(&f->made[at].at)) return 0;
    for (u32 i = 0; i < f->ids; i++) if (!same_four(f->made[at].num[i], num[f->id[i]])) return 0;
    return 1;
}
static void use_fp(Fp *f, const float (*num)[4]) {
    if (!same_numbers(f, f->last, num)) {
        u32 mark = 2166136261u; for (u32 i = 0; i < f->ids; i++) { const u32 *w = (const u32 *)num[f->id[i]]; for (int c = 0; c < 4; c++) mark = (mark ^ w[c]) * 16777619u; mark ^= mark >> 15; }
        u32 at = 0; while (at < COPIES && !(f->mark[at] == mark && same_numbers(f, at, num))) at++;
        if (at == COPIES) {
        at = f->next; u32 *to = rsx_program(f->words * 4, &f->made[at].at);
        if (to) { f->mark[at] = mark; f->next = (at + 1) % COPIES; } else { at = COPIES; to = rsx_ring(f->words * 4, &f->made[at].at.offset); f->turn = rsx_turn; }
        if (!f->made[at].num && !(f->made[at].num = memalign(16, f->ids * 16 + 16))) k_fatal("no memory for a program's numbers");
        for (u32 i = 0; i < f->ids; i++) memcpy(f->made[at].num[i], num[f->id[i]], 16);
        memcpy(to, f->w, f->words * 4);
        for (u32 i = 0; i < f->patches; i++) { const float *n = num[f->patch[i].id]; for (int c = 0; c < 4; c++) { u32 b = fbits(n[c]); to[f->patch[i].word + c] = b << 16 | b >> 16; } }
        }
        f->last = at;
    }
    rsx_reg(NV40TCL_FP_ADDRESS, f->made[f->last].at.offset | NV40TCL_FP_ADDRESS_DMA0);      // always: that is when the RSX reads it again
    state(NV40TCL_FP_CONTROL, ((f->regs + 1) & ~1u) << 24 | 1 << 10 | 0x40 | (f->kill ? NV40TCL_FP_CONTROL_KIL : 0));
}
static u64 spent_new;     // making what is needed for the first time: textures and programs
#define VPS 256
typedef struct { u32 k[20]; VpIn in[16]; } VpKey;
static struct { VpKey k; Vp v; } vps[VPS]; static u32 vp_marks[VPS]; static int nvps, last_vp;
static struct { FpKey k; Fp f; } fps[512]; static u32 fp_marks[512]; static int nfps, last_fp;
static Vp copy_vp; static Fp copy_fp, show_fp, ui_fp; static FpCode building_fp; static VpCode building_vp;
static Vp *find_vp(const VpIn in[16], u32 want) {
    VpKey k; memset(&k, 0, sizeof k); k.k[0] = pica_program(); k.k[1] = R[0x2BA] & 0xffff; k.k[2] = R[0x2B0] & 0xffff; memcpy(k.k + 3, &R[0x2B1], 16); k.k[7] = R[0x4F] & 7; memcpy(k.k + 8, &R[0x50], 28); k.k[15] = R[0x2BD]; k.k[16] = want; memcpy(k.in, in, sizeof k.in);
    if (nvps && !memcmp(&vps[last_vp].k, &k, sizeof k)) return &vps[last_vp].v;
    u32 h = hash((u32 *)&k, sizeof k / 4); for (int i = 0; i < nvps; i++) if (vp_marks[i] == h && !memcmp(&vps[i].k, &k, sizeof k)) { last_vp = i; return &vps[i].v; }
    if (nvps == VPS) { for (int i = 0; i < nvps; i++) free(vps[i].v.w); nvps = 0; k_log("too many vertex programs: starting over"); memset(vps, 0, sizeof vps); }
    u64 began = k_tb(); int i = last_vp = nvps++; vps[i].k = k; vp_marks[i] = h; vp_build(&building_vp, pica.prog, pica.swz, R, want, in); take_vp(&vps[i].v, &building_vp);
    if (building_vp.why) k_log("vertex program %d: entry %x, not possible: %s", i, k.k[1], building_vp.why);
    spent_new += k_tb() - began; return &vps[i].v;
}
static Fp *find_fp(void) {
    FpKey k; fp_key(&k, R); if (!set[S_FOG] && (k.buffer & 7) == 5) k.buffer &= ~7u; if (nfps && !memcmp(&fps[last_fp].k, &k, sizeof k)) return &fps[last_fp].f;
    u32 h = hash((u32 *)&k, sizeof k / 4); for (int i = 0; i < nfps; i++) if (fp_marks[i] == h && !memcmp(&fps[i].k, &k, sizeof k)) { last_fp = i; return &fps[i].f; }
    if (nfps == 512) { for (int i = 0; i < nfps; i++) { free(fps[i].f.w); free(fps[i].f.patch); for (int c = 0; c <= COPIES; c++) free(fps[i].f.made[c].num); } nfps = 0; k_log("too many pixel programs: starting over"); memset(fps, 0, sizeof fps); }
    u64 began = k_tb(); int i = last_fp = nfps++; fps[i].k = k; fp_marks[i] = h; fp_build(&building_fp, &k); take_fp(&fps[i].f, &building_fp);
    if (building_fp.why) k_log("pixel program %d: lights %u, not possible: %s", i, k.light ? k.n + 1 : 0, building_fp.why);
    spent_new += k_tb() - began; return &fps[i].f;
}

// ---- textures
static void play_plain(void);
#define TEXS 1024
typedef struct { u32 va, fmt, w, h, levels, mark, checked, drawn, offset, bytes; void *mem; int hd; } Tex;
static Tex texs[TEXS]; static int ntexs; static struct { void *p; u32 when; } old[256]; static int nold;
static void retire(void *p) { if (!p) return; if (nold == 256) { play_plain(); rsx_finish(); for (int i = 0; i < nold; i++) rsx_free(old[i].p); nold = 0; } old[nold].p = p; old[nold++].when = frame; }
static void free_old(void) { int n = 0; for (int i = 0; i < nold; i++) if (frame - old[i].when > 3) rsx_free(old[i].p); else old[n++] = old[i]; nold = n; }
static u32 mark_of(u32 va, u32 bytes) { const u32 *w = P(va & ~3u); u32 n = bytes / 4; if (n <= 2048) return hash(w, n); u32 h = 2166136261u, step = n / 1024 | 1; for (u32 i = 0; i < n; i += step) { __builtin_prefetch(w + i + 8 * step); h = (h ^ w[i]) * 16777619u; } return h; }
static void *room(u32 bytes, u32 *offset) {
    void *p = rsx_alloc(bytes, offset); if (p) return p;
    k_log("graphics memory is full: %u textures, %u MB", textures, texture_bytes >> 20);
    for (int age = 120; !p && age >= 0; age = age > 8 ? age / 4 : age - 4) {
        play_plain(); rsx_finish(); for (int i = 0; i < nold; i++) rsx_free(old[i].p); nold = 0; if (hd_drop()) { p = rsx_alloc(bytes, offset); if (p) break; }
        for (int i = 0; i < ntexs; i++) if (texs[i].mem && (int)(frame - texs[i].drawn) > age) { rsx_free(texs[i].mem); texs[i].mem = 0; textures--; texture_bytes -= texs[i].bytes; }
        p = rsx_alloc(bytes, offset);
    }
    return p;
}
static Tex *find_tex(u32 va, u32 fmt, u32 w, u32 h, u32 levels) {
    static u16 last[1024]; u16 *hint = &last[(va >> 7 ^ va >> 17 ^ fmt * 37 ^ w) & 1023]; Tex *t = 0, *spare = 0;     // most are where they were
    if (*hint < ntexs) { Tex *q = &texs[*hint]; if (q->va == va && q->fmt == fmt && q->w == w && q->h == h && q->levels == levels) t = q; }
    if (!t) for (int i = 0; i < ntexs; i++) { Tex *q = &texs[i]; if (q->va == va && q->fmt == fmt && q->w == w && q->h == h && q->levels == levels) { t = q; break; } if (!q->mem && !spare) spare = q; }
    if (!t) { if (ntexs < TEXS) t = &texs[ntexs++]; else if (spare) t = spare; else { t = texs; for (int i = 1; i < ntexs; i++) if (texs[i].drawn < t->drawn) t = &texs[i]; retire(t->mem); textures--; texture_bytes -= t->bytes; } memset(t, 0, sizeof *t); t->va = va; t->fmt = fmt; t->w = w; t->h = h; t->levels = levels; }
    *hint = t - texs; t->drawn = frame; if (t->mem && t->checked == frame + 1) return t;
    u32 src = 0, texels = 0; for (u32 l = 0; l < levels; l++) { src += (w >> l) * (h >> l) * tex_bits[fmt] / 8; texels += (w >> l) * (h >> l); }
    t->checked = frame + 1; u64 t0 = k_tb(); u32 m = mark_of(va, src); spent_marks += k_tb() - t0; if (t->mem && t->mark == m) return t;
    t0 = k_tb(); if (t->mem) { retire(t->mem); textures--; texture_bytes -= t->bytes; }      // the RSX may still read the one before
    t->mark = m; t->bytes = texels * 4; t->mem = room(t->bytes, &t->offset); if (!t->mem) return 0;
    textures++; texture_bytes += t->bytes; decodes++;
    static u32 *buf; static u32 have; if (have < t->bytes) { free(buf); buf = memalign(128, t->bytes); have = buf ? t->bytes : 0; if (!buf) k_fatal("no memory for a texture of %u bytes", t->bytes); }
    u32 *to = buf; for (u32 l = 0; l < levels; l++) { tex_decode(to, va, fmt, w >> l, h >> l); to += (w >> l) * (h >> l); va += (w >> l) * (h >> l) * tex_bits[fmt] / 8; }
    memcpy(t->mem, buf, t->bytes); rsx_reg(NV40TCL_TEX_CACHE_CTL, 1); t->hd = hd_find(t->va, (w * h) * tex_bits[fmt] / 8, w, h, fmt); spent_new += k_tb() - t0; return t;
}
static void set_texture(int u, u32 offset, u32 format, u32 levels, u32 w, u32 h, u32 pitch, u32 wrap, u32 control, u32 filter) {
    state(NV40TCL_TEX_OFFSET(u), offset); state(NV40TCL_TEX_FORMAT(u), levels << 16 | format << 8 | 2 << 4 | 1 << 3 | 1); state(NV40TCL_TEX_WRAP(u), wrap); state(NV40TCL_TEX_ENABLE(u), control);
    state(NV40TCL_TEX_SWIZZLE(u), 0xAAE4); state(NV40TCL_TEX_FILTER(u), filter); state(NV40TCL_TEX_SIZE0(u), w << 16 | h); state(NV40TCL_TEX_SIZE1(u), 1 << 20 | pitch);
}
enum { ARGB = 0x85, ARGB_ROWS = 0xA5, FLOATS_ROWS = 0xBA /* four of 16 bits */, ON = 1u << 31, CONV = 1 << 13 };

// ---- what the 3DS draws into, and the pictures it takes from there
typedef struct { u32 addr, w, h; int turned, depth, samples; void *mem; u32 offset, pitch, pw, ph; float fx, fy; int clear; u32 clear_value; Touch touch; int hud, ready; } Surf;   // fx, fy: pixels to one of the 3DS's; ready: a picture between is there
static Surf surfs[24], pics[16], mids[16], touch_c, touch_z; static int nsurfs, npics; static Surf *colour, *zeta; static int target_set;
static struct { u32 from, to, value; } fills[8]; static u32 nfills;
static int make(Surf *s, u32 addr, u32 w, u32 h, int turned, int depth, int samples) {
    memset(s, 0, sizeof *s); s->addr = addr; s->w = w; s->h = h; s->turned = turned; s->depth = depth; s->samples = samples; float line = rsx_h / 240.f;
    s->fy = turned ? line : SCALE; s->fx = !turned ? SCALE : h == 400 && single ? rsx_w / 400.f : h == 400 ? rsx_w * .7f / 400 : line; if (turned && h == 400 && !single) s->fy = s->fx;
    s->pw = (turned ? h : w) * s->fx + .5f; s->ph = (turned ? w : h) * s->fy + .5f; s->pitch = (s->pw * 4 * (samples > 1 ? 2 : 1) + 63) & ~63u;
    u32 rows = s->ph * (samples > 2 ? 2 : 1), tp = turned && h == 400 ? rsx_tiled_pitch(s->pitch) : 0;      // the upper screen's are the large ones
    if (tp && (s->mem = rsx_alloc_tiled(tp, rows, depth, &s->offset))) s->pitch = tp;
    if (!s->mem) s->mem = room(s->pitch * ((rows + 63) & ~63u), &s->offset); if (!s->mem) k_fatal("no graphics memory for a buffer of %u x %u", s->pw, s->ph); return 1;
}
static Surf *surface(u32 addr, u32 w, u32 h, int depth) {
    for (int i = 0; i < nsurfs; i++) if (surfs[i].addr == addr && surfs[i].w == w && surfs[i].h == h && surfs[i].depth == depth) return &surfs[i];
    if (nsurfs == 24) { play_plain(); rsx_finish(); for (int i = 0; i < nsurfs; i++) rsx_free(surfs[i].mem); nsurfs = 0; colour = zeta = 0; k_log("too many buffers: starting over"); }
    Surf *s = &surfs[nsurfs++]; { int t = w == 240 && (h == 400 || h == 320); make(s, addr, w, h, t, depth, t ? 1 << set[S_AA] : 1); } s->clear = 1; s->clear_value = depth ? 0xffffff : 0;
    for (u32 i = nfills > 8 ? nfills - 8 : 0; i < nfills; i++) if (fills[i & 7].from <= addr && addr < fills[i & 7].to) s->clear_value = fills[i & 7].value;
    k_log("buffer %08x: %u x %u%s", addr, w, h, depth ? ", depth" : ""); return s;
}
static Surf *inside(u32 va) { for (int i = nsurfs - 1; i >= 0; i--) if (!surfs[i].depth && va >= surfs[i].addr && va < surfs[i].addr + surfs[i].w * surfs[i].h * 4) return &surfs[i]; return 0; }
static void set_target(u32 c, u32 pitch, u32 z, u32 zpitch, u32 w, u32 h, int samples) { rsx_target(c, pitch, z, zpitch, w, h, samples); rsx_cmd(NV40TCL_VIEWPORT_HORIZ, 2); rsx_word(w << 16); rsx_word(h << 16); }
static void clear(void) {
    u32 mask = 0; if (colour->clear) mask |= 0xF0; if (zeta->clear) mask |= 3; if (!mask) return;
    scissor(0, 0, colour->pw, colour->ph); state(NV40TCL_COLOR_MASK, 0x01010101); state(NV40TCL_DEPTH_WRITE_ENABLE, 1); state(STENCIL_MASK, 0xff);
    u32 v = colour->clear_value; if (colour->turned && v == 0x0000FFFF) v = 0xFF;      // the blue the sky covers: black until the sky is there
    u32 z = zeta->clear_value; rsx_reg(NV40TCL_CLEAR_VALUE_COLOR, v >> 8 | v << 24); rsx_reg(NV40TCL_CLEAR_VALUE_DEPTH, z << 8 | z >> 24); rsx_reg(NV40TCL_CLEAR_BUFFERS, mask); colour->clear = zeta->clear = 0;
}
enum { OTHER, TOP, TOUCH };
static int bind_target(int what) {
    u32 dim = R[0x11E], w = dim & 0x7ff, h = (dim >> 12 & 0x3ff) + 1, c = pa_to_va(R[0x11D] << 3), z = pa_to_va(R[0x11C] << 3); if (!w || (!c && !z)) return 0;
    if (!z || z == c) z = 1; if (!c) c = 2;              // one that is not there still gets a place of its own
    if (what == TOUCH) {
        if (colour != &touch_c || !target_set) { colour = &touch_c; zeta = &touch_z; rsx_reg(NV40TCL_WAIT_FOR_IDLE, 0); set_target(colour->offset, colour->pitch, zeta->offset, zeta->pitch, colour->pw, colour->ph, colour->samples); target_set = 1; }
    } else if (!colour || !zeta || colour->addr != c || zeta->addr != z || colour->w != w || colour->h != h || !target_set) {
        int n = nsurfs; Surf *a = surface(c, w, h, 0); int ai = a - surfs; zeta = surface(z, w, h, 1); colour = &surfs[ai]; if (nsurfs < n) { colour = surface(c, w, h, 0); zeta = surface(z, w, h, 1); }
        rsx_reg(NV40TCL_WAIT_FOR_IDLE, 0); set_target(colour->offset, colour->pitch, zeta->offset, zeta->pitch, colour->pw, colour->ph, colour->samples); target_set = 1;
    }
    clear(); return 1;
}
static void bind_textures(u32 tex) {
    static const u16 at[3] = { 0x81, 0x91, 0x99 }, fm[3] = { 0x8E, 0x96, 0x9E };
    for (int u = 0; u < 3; u++) {
        if (!(tex >> u & 1)) { state(NV40TCL_TEX_ENABLE(u), 0); continue; }
        const u32 *r = R + at[u]; u32 dim = r[1], par = r[2], lod = r[3], h = dim & 0x7ff, w = dim >> 16 & 0x7ff, fmt = R[fm[u]] & 15, va = pa_to_va(r[4] << 3); static const u8 wr[8] = { 3, 4, 1, 2, 3, 4, 1, 1 };
        u32 wrap = wr[par >> 12 & 7] | wr[par >> 8 & 7] << 8 | 3 << 16, mag = par >> 1 & 1 ? 2 : 1, lin = par >> 2 & 1, levels = (lod >> 16 & 15) + 1, bc = r[0];
        if (!u && par >> 28 & 7 && new_one(7, par >> 28, w, h, fmt)) k_log("texture 0 is of kind %u (%u x %u, format %u)", par >> 28 & 7, w, h, fmt);
        state(0x1a1c + 32 * u, (bc & 0xff00ff00) | (bc & 255) << 16 | (bc >> 16 & 255));
        Surf *s = va >= VA_VRAM && va < VA_VRAM_END ? inside(va) : 0;
        if (s && s != colour) {
            if (new_one(8, va, w, h, fmt)) k_log("a buffer as a texture: %08x %u x %u format %u (the buffer %u x %u%s)", va, w, h, fmt, s->w, s->h, s->turned ? ", upright" : "");
            rsx_reg(NV40TCL_WAIT_FOR_IDLE, 0); rsx_reg(NV40TCL_TEX_CACHE_CTL, 1); set_texture(u, s->offset, ARGB_ROWS, 1, s->pw * (s->samples > 1 ? 2 : 1), s->ph * (s->samples > 2 ? 2 : 1), s->pitch, 3 | 3 << 8 | 3 << 16, ON, mag << 24 | mag << 16 | CONV); continue;
        }
        if (!w || !h || !va || fmt > 13 || w & (w - 1) || h & (h - 1) || va < VA_LINEAR || va >= VA_VRAM_END) { state(NV40TCL_TEX_ENABLE(u), 0); if (new_one(9, va, w, h, fmt)) k_log("a texture that is not one: %08x %u x %u format %u", va, w, h, fmt); continue; }
        while (levels > 1 && ((w >> (levels - 1)) < 8 || (h >> (levels - 1)) < 8)) levels--;
        Tex *t = find_tex(va, fmt, w, h, levels); if (!t) { state(NV40TCL_TEX_ENABLE(u), 0); continue; }
        u32 min = lin ? 2 : 1, bias = 0, most = 0, least = 0;
        if (levels > 1) { min = par >> 24 & 1 ? (lin ? 6 : 5) : (lin ? 4 : 3); most = (levels - 1) << 8; least = lod >> 24 & 15; if (least >= levels) least = levels - 1; least <<= 8; bias = (lod & 0x1fff); }
        HdView hv; if (set[S_HD] && t->hd >= 0 && hd_view(t->hd, &hv)) { set_texture(u, hv.offset, 0x88 /* DXT5 */, hv.levels, hv.w, hv.h, 0, wrap, ON | (hv.levels - 1) << 15, mag << 24 | (hv.levels > 1 ? 6 : 2) << 16 | CONV); continue; }
        set_texture(u, t->offset, ARGB, levels, w, h, 0, wrap, ON | least << 19 | most << 7, mag << 24 | min << 16 | CONV | bias);
    }
}
// The game goes round the same few dozen sets of light tables in every picture. A set stays in graphics memory, known by what
// is in it; a set used by either of the last two pictures is not written over.
typedef struct { u32 a, b; } Sum;
static Sum sum_of(const u32 *w, u32 n) { u32 a = 1, b = 2; while (n--) { a = (a << 5 | a >> 27) + *w++; b = ((b ^ a) << 11 | (b ^ a) >> 21) + a * 5; } return (Sum){ a, b }; }
static void bind_tables(const FpKey *k) {
    enum { SETS = 64, ROW = 2 * FP_TABLE_WIDTH, BYTES = 25 * ROW * 4 };
    static u32 rows[25 * ROW] __attribute__((aligned(16))), offset, turn, fog = ~0u; static Sum row[25], in[25] /* what `rows` holds */; static int first = 1, slot = -1; int change = first;
    static struct { Sum of; u32 turn, at; void *p; } kept_sets[SETS]; static int nsets;
    if (first) { memset(in, 0, sizeof in); for (int l = 0; l < 24; l++) row[l] = sum_of(pica.light[l], 256); pica.light_dirty = 0; first = 0; }
    if (k->light && pica.light_dirty) { u32 d = pica.light_dirty & 0xffffff; pica.light_dirty = 0; for (int l = 0; l < 24; l++) if (d >> l & 1) { row[l] = sum_of(pica.light[l], 256); change = 1; } }
    if (fog != pica.fog_version) { fog = pica.fog_version; row[24] = sum_of(pica.fog, 128); change = 1; }
    if (change || (slot < 0 && turn != rsx_turn)) {
        Sum of = sum_of((const u32 *)row, 50); int old = -1; slot = -1;
        for (int i = 0; i < nsets; i++) { if (kept_sets[i].of.a == of.a && kept_sets[i].of.b == of.b) { slot = i; break; } if (kept_sets[i].turn + 2 <= rsx_turn && (old < 0 || kept_sets[i].turn < kept_sets[old].turn)) old = i; }
        if (slot < 0) {
            for (int l = 0; l < 25; l++) if (in[l].a != row[l].a || in[l].b != row[l].b) { in[l] = row[l]; if (l < 24) fp_table(rows + l * ROW, pica.light[l]); else fp_fog(rows + 24 * ROW, pica.fog); }
            if (nsets < SETS && (kept_sets[nsets].p = rsx_alloc(BYTES, &kept_sets[nsets].at))) old = nsets++;
            tables_sent++; if (old >= 0) { memcpy(kept_sets[old].p, rows, BYTES); kept_sets[old].of = of; slot = old; } else { memcpy(rsx_ring(BYTES, &offset), rows, BYTES); turn = rsx_turn; }
            rsx_reg(NV40TCL_TEX_CACHE_CTL, 1);
        }
    }
    if (slot >= 0) { kept_sets[slot].turn = rsx_turn; offset = kept_sets[slot].at; }
    set_texture(3, offset, FLOATS_ROWS, 1, FP_TABLE_WIDTH, 32, ROW * 4, 3 | 3 << 8 | 3 << 16, ON, 2 << 24 | 2 << 16 | CONV);     // the RSX goes between two entries
}

// ---- vertices
static void array(int slot, int on, u32 at, u32 stride, u32 n, u32 type) { state(NV40TCL_VTXFMT(slot), on ? stride << 8 | n << 4 | type : 2); if (on) state(NV40TCL_VTXBUF_ADDRESS(slot), at); }
static void constant_attribute(int slot, const float *v) {
    array(slot, 0, 0, 0, 0, 0); rsx_cmd(0x1c00 + 16 * slot, 4); for (int i = 0; i < 4; i++) rsx_word(fbits(v[i]));
}
typedef struct { u8 kind /* 0 the same for all, 1 from memory, 2 made into numbers */, buffer, type, n, reg; u32 at; } Attr;
static Attr attr[12]; static int nattr; static struct { u32 va, stride, span; } buffers[12];
static void read_layout(VpIn in[16]) {
    u32 lo = R[0x201], hi = R[0x202]; u64 perm = R[0x2BB] | (u64)R[0x2BC] << 32; nattr = (hi >> 28) + 1; if (nattr > 12) nattr = 12;
    memset(in, 0, 16 * sizeof *in); memset(attr, 0, sizeof attr); for (int a = 0; a < nattr; a++) attr[a].reg = perm >> 4 * a & 15;
    for (int l = 0; l < 12; l++) {
        u32 cl = R[0x204 + 3 * l], ch = R[0x205 + 3 * l], n = ch >> 28, o = 0; buffers[l].stride = ch >> 16 & 255; buffers[l].va = pa_to_va(((R[0x200] & 0x1fffffff) << 3) + R[0x203 + 3 * l]); buffers[l].span = 0;
        for (u32 k = 0; k < n; k++) {
            u32 c = k < 8 ? cl >> 4 * k & 15 : ch >> 4 * (k - 8) & 15; if (c >= 12) { o = ((o + 3) & ~3u) + (c - 11) * 4; continue; }
            u32 f = c < 8 ? lo >> 4 * c & 15 : hi >> 4 * (c - 8) & 15, type = f & 3, m = (f >> 2) + 1, size = type < 2 ? 1 : type == 2 ? 2 : 4; o = (o + size - 1) & ~(size - 1);
            if (c < (u32)nattr) {
                Attr *a = &attr[c]; a->buffer = l; a->type = type; a->n = m; a->at = o; u32 first = size == 4 ? 0 : (o & 3) / size;
                a->kind = buffers[l].stride & 3 || !buffers[l].stride || buffers[l].va & 3 || first + m > 4 ? 2 : 1;
                if (a->kind == 1 && type != 3) { VpIn *v = &in[a->reg]; v->n = m; v->sign = type == 0; v->swz = 0; for (u32 i = 0; i < 4; i++) { u32 q = first + (i < m ? i : m - 1); v->swz |= (type == 2 ? q ^ 1 : q ^ 3) << (6 - 2 * i); } }
            }
            o += m * size;
        }
        buffers[l].span = (o + 3) & ~3u;
    }
}
static void send_vertices(u32 first, u32 count, u32 used) {
    u32 at[12] = { 0 };
    for (int a = 0; a < nattr; a++) {
        Attr *q = &attr[a]; int s = q->reg; if (!(used >> s & 1)) continue;
        if (!q->kind) { constant_attribute(s, pica.fixed[a]); continue; }
        u32 l = q->buffer, st = buffers[l].stride, va = buffers[l].va + first * st;
        if (q->kind == 1) {
            if (!at[l]) { u32 n = (count - 1) * st + buffers[l].span; sent_bytes += n; memcpy(rsx_ring(n + 16, &at[l]), P(va), n); }
            if (q->type == 3) array(s, 1, at[l] + q->at, st, q->n, 2); else array(s, 1, at[l] + (q->at & ~3u), st, q->type == 2 && (q->at >> 1 & 1) + q->n <= 2 ? 2 : 4, q->type == 2 ? 5 : 7);
            continue;
        }
        u32 to; float *f = rsx_ring(count * 16, &to); slow += count; va += q->at;
        for (u32 i = 0; i < count; i++, va += st, f += 4) { float v[4] = { 0, 0, 0, 1 }; for (int c = 0; c < q->n; c++) v[c] = q->type == 0 ? (float)(int8_t)rd8(va + c) : q->type == 1 ? (float)rd8(va + c) : q->type == 2 ? (float)(s16)rd16(va + 2 * c) : rdf(va + 4 * c); memcpy(f, v, 16); }
        array(s, 1, to, 16, 4, 2);
    }
}

static const u16 compare[8] = { 0x200, 0x207, 0x202, 0x205, 0x201, 0x203, 0x204, 0x206 };
static void draw_state(int layer) {
    int turned = colour->turned; float fx = colour->fx, fy = colour->fy, vw = pica_f24(R[0x41]) * (turned ? fy : fx), vh = pica_f24(R[0x43]) * (turned ? fx : fy); int vx = R[0x68] & 0x3ff, vy = R[0x68] >> 16 & 0x3ff; if (vx & 0x200) vx -= 0x400; if (vy & 0x200) vy -= 0x400;
    // depth: z / w goes from 0, near, to -1; with the 3DS's depth in w only its order counts, and its offset moves w a little
    float zs = pica_f24(R[0x4D]), zo = pica_f24(R[0x4E]), ds = zs, dof = zo; if (!(R[0x6D] & 1)) { ds = zs <= 0 ? -1 : 1; dof = zs <= 0 ? 0 : 1; if (zs < 0 && zo) { float k = zo / -zs, m = 1 / (1 + k); ds = -m; dof = 1 - m; } }
    float v[8]; v[3] = v[7] = 0; v[6] = ds * .5f; v[2] = dof - ds * .5f;      // the program hands over z as 2 * z / w + 1
    if (turned) { v[0] = ((int)colour->h - vy) * fx - vh; v[4] = -vh; v[1] = ((int)colour->w - vx) * fy - vw; v[5] = -vw; }
    else { v[0] = vx * fx + vw; v[4] = vw; v[1] = vy * fy + vh; v[5] = vh; }
    viewport(v);
    int x0 = 0, y0 = 0, x1 = colour->w, y1 = colour->h;
    if (R[0x65] & 3) { int a = R[0x66] & 0x3ff, b = R[0x66] >> 16 & 0x3ff, c = (R[0x67] & 0x3ff) + 1, d = (R[0x67] >> 16 & 0x3ff) + 1; if (a > x0) x0 = a; if (b > y0) y0 = b; if (c < x1) x1 = c; if (d < y1) y1 = d; }
    if (x1 < x0) x1 = x0; if (y1 < y0) y1 = y0;
    float a0 = turned ? colour->h - y1 : x0, a1 = turned ? colour->h - y0 : x1, b0 = turned ? colour->w - x1 : y0, b1 = turned ? colour->w - x0 : y1; int sx = a0 * fx + .5f, sy = b0 * fy + .5f, ex = a1 * fx + .5f, ey = b1 * fy + .5f;
    scissor(sx, sy, ex - sx, ey - sy);
    u32 cull = R[0x40] & 3; state(NV40TCL_CULL_FACE_ENABLE, cull == 1 || cull == 2); if (cull == 1 || cull == 2) state(NV40TCL_CULL_FACE, (cull == 1) == turned ? 0x405 : 0x404);
    u32 om = R[0x107], on = R[0x114] & 3 || R[0x115] & 3, bl = R[0x101], sf = R[0x105], so = R[0x106];
    int test = on && om & 1, write = on && om >> 12 & 1 && R[0x115] & 2; state(NV40TCL_DEPTH_TEST_ENABLE, test || write); state(NV40TCL_DEPTH_FUNC, test ? compare[om >> 4 & 7] : 0x207); state(NV40TCL_DEPTH_WRITE_ENABLE, write);
    int st = on && sf & 1 && (R[0x116] & 3) == 3; state(STENCIL_ON, st);
    if (st) {
        static const u16 op[8] = { 0x1E00, 0, 0x1E01, 0x1E02, 0x1E03, 0x150A, 0x8507, 0x8508 }; state(STENCIL_MASK, R[0x115] & 1 ? sf >> 8 & 255 : 0); state(0x330, compare[sf >> 4 & 7]); state(0x334, sf >> 16 & 255); state(0x338, sf >> 24);
        state(0x33c, op[so & 7]); state(0x340, op[so >> 4 & 7]); state(0x344, op[so >> 8 & 7]);
    }
    u32 cm = R[0x113] & 15 ? om >> 8 & 15 : 0; state(NV40TCL_COLOR_MASK, (cm & 1 ? 0x10000 : 0) | (cm & 2 ? 0x100 : 0) | (cm & 4 ? 1 : 0) | (cm & 8 ? 0x1000000 : 0));
    int blend = R[0x100] >> 8 & 1; static const u16 fac[16] = { 0, 1, 0x300, 0x301, 0x306, 0x307, 0x302, 0x303, 0x304, 0x305, 0x8001, 0x8002, 0x8003, 0x8004, 0x308, 0 }, eq[8] = { 0x8006, 0x800A, 0x800B, 0x8007, 0x8008, 0x8006, 0x8006, 0x8006 };
    state(NV40TCL_BLEND_ENABLE, blend);
    if (blend) {
        u32 c = R[0x103]; state(NV40TCL_BLEND_FUNC_SRC, fac[bl >> 24 & 15] << 16 | fac[bl >> 16 & 15]); state(NV40TCL_BLEND_FUNC_SRC + 4, fac[bl >> 28 & 15] << 16 | fac[bl >> 20 & 15]);
        state(NV40TCL_BLEND_EQUATION, eq[bl >> 8 & 7] << 16 | eq[bl & 7]); state(NV40TCL_BLEND_COLOR, (c & 0xff00ff00) | (c & 255) << 16 | (c >> 16 & 255));
    }
    if (layer) {        // what is behind it goes over the game later: alpha keeps how much of the game shows through
        u32 cf = blend ? fac[bl >> 16 & 15] : 1, ct = blend ? fac[bl >> 20 & 15] : 0; state(NV40TCL_BLEND_ENABLE, 1); state(NV40TCL_BLEND_FUNC_SRC, cf); state(NV40TCL_BLEND_FUNC_SRC + 4, (ct == 0 || ct == 1 || ct == 0x302 || ct == 0x303 ? ct : 1) << 16 | ct);
        state(NV40TCL_BLEND_EQUATION, 0x80060000u | (blend ? eq[bl & 7] : 0x8006)); if (cm & 7) state(NV40TCL_COLOR_MASK, value[NV40TCL_COLOR_MASK >> 2] | 0x1000000);
    }
    static const u16 lo[16] = { 0x1500, 0x1501, 0x1502, 0x1503, 0x150F, 0x150C, 0x1505, 0x150A, 0x150E, 0x1507, 0x1508, 0x1506, 0x1509, 0x1504, 0x150B, 0x150D };
    u32 l = R[0x102] & 15; if (!blend && l == 6) { l = 3; state(NV40TCL_COLOR_MASK, 0); }      // the colour stays as it is: shadow volumes
    int logic = !blend && l != 3; state(NV40TCL_COLOR_LOGIC_OP_ENABLE, logic); if (logic) state(NV40TCL_COLOR_LOGIC_OP, lo[l]);
    state(NV40TCL_DEPTH_CONTROL, 1);
}
// ---- the upper screen's draws are kept until all of them are there, then sent once as they are, and at 60 pictures a
// second once more before that, half way from the frame before
typedef struct { u32 at, n; float rest[6][4]; float (*cf)[4]; } Kept;
static struct { u32 *buf, used, turn; int n, from, on, whole; } rec;   // from: those before it have been sent
static int keeping;      // one is being put in rec
static Kept kept[INTERP_MOST];
enum { REC_WORDS = 384 << 10 };
static int part = 2 /* 0 the upper screen, 1 its other eye, 2 after that */, touching; static struct { u32 top, bottom; int on; } soon;
static void forget(void) { memset(known, 0, sizeof known); memset(sent_known, 0, sizeof sent_known); }
static void next_frame(void) { rsx_next(); frame++; free_old(); hd_tick(frame); }
static void play(int middle) {
    static float cf[96][4] __attribute__((aligned(16))); memset(sent_known, 0, sizeof sent_known);
    for (int i = middle ? 0 : rec.from; i < rec.n; i++) {
        Kept *k = &kept[i]; rsx_room(); const float (*c)[4] = (const float (*)[4])k->cf; if (middle) { interp_middle(i, cf); c = (const float (*)[4])cf; }
        if (i + 1 < rec.n) { const char *next = (const char *)(rec.buf + k[1].at); for (u32 a = 0; a < k[1].n * 4 && a < 1024; a += 128) __builtin_prefetch(next + a); if (!middle) for (int a = 0; a < 1536; a += 128) __builtin_prefetch((const char *)k[1].cf + a); }
        constants(0, c, 96); constants(VPC_K, (const float (*)[4])k->rest, 6); memcpy(rsx_at, rec.buf + k->at, k->n * 4); rsx_at += k->n;
    }
}
static void empty(void) { rec.n = rec.from = 0; rec.used = 0; interp_forget(); interp_start(); forget(); vp_turn = ++vp_turns; vp_used = 0; target_set = 0; }
static void play_plain(void) {                  // before all of them are there: something has to make room
    rec.whole = 0; if (!rec.on || rec.from == rec.n) return; u32 *here = keeping ? rsx_aside_end() : 0; play(0); rec.from = rec.n; if (here) rsx_aside(here); else empty();
}
// A picture between costs as much drawing as a whole one, and the game waits for the drawing. So where the game falls behind
// its own 30 pictures a second they are left out, and tried again later: each time that fails, twice as long after.
// Where the game itself makes more than 30 (its logo, while it loads) there is nothing to put between, and the logo's scene
// does not wait for the drawing: with more of it than fits, loading never had its turn. So it begins without them.
// The wait is cut short when the scene has become light: one between adds up to three quarters of a picture's drawing.
static struct { u64 at, work, sum; u32 n, slow, bad, good; int off; u32 left, wait, rest, least, light; u64 game, fresh; } pace = { .wait = 600, .least = 90, .off = 1 };
static u64 worked;            // by the graphics thread, waiting for the RSX counted in
static int keeps_up(void) {
    if (!set[S_FPS60]) { memset(&pace, 0, sizeof pace); pace.wait = 600; pace.least = 90; pace.off = 1; return 0; }
    u64 t = k_tb(), d = t - pace.at, once = spent_new - pace.fresh; pace.at = t; pace.fresh = spent_new; if (pace.left) pace.left--; if (pace.rest) pace.rest--;
    if (d > 79800ull * 400) { pace.n = pace.slow = pace.bad = 0; pace.sum = 0; pace.light = 0; pace.game = k_ran; pace.work = worked - rsx_flip_waited; return !pace.off; }     // it was loading, or paused
    // What was made for the first time is there from now on: it says nothing about how heavy the scene is
    pace.work += once; if (d > 79800ull * 34) d -= d - 79800ull * 34 < once ? d - 79800ull * 34 : once;
    pace.sum += d; pace.slow += d > 79800ull * 40; if (++pace.n < 30) return !pace.off;
    int slow = pace.slow, each = pace.sum / 30 / 7980 /* tenths of a ms */, own = each < 300; u32 most = worked - rsx_flip_waited > pace.work ? (worked - rsx_flip_waited - pace.work) / 30 / 7980 : 0, work = most / 10, ran = (k_ran - pace.game) / 30 / 7980, both = ran + most * 7 / 4; pace.game = k_ran; pace.n = pace.slow = 0; pace.sum = 0; pace.work = worked - rsx_flip_waited;
    if (pace.off) { if (pace.left && !own && slow < 3 && both < 290) { if (++pace.light >= 2 && !pace.rest) pace.left = 0; } else pace.light = 0; if (!pace.left && !own && slow < 3 && work < 15 && both < 340) { pace.off = 0; pace.bad = pace.good = 0; interp_forget(); k_log("60 pictures a second: drawing took %u ms each", work); } }
    else if (own) { pace.off = 1; pace.bad = 0; interp_forget(); }
    else if (each < 350 || work < 16) { /* as many as there should be, or it is not the drawing that takes so long */ pace.bad = 0; if (++pace.good == 60) { pace.wait = 600; pace.least = 90; } }
    else if (++pace.bad == 2) { pace.off = 1; pace.light = 0; pace.rest = pace.least; if (pace.least < 360) pace.least *= 2; pace.left = pace.wait; if (pace.wait < 9600) pace.wait *= 2; interp_forget(); k_log("30 pictures a second for now: the game's own came every %d.%d ms, drawing took %u of them", each / 10, each % 10, work); }
    return !pace.off;
}
// The picture that took the most drawing since the log last told: the average hides the few that come too late
static struct { u64 parts[S_PARTS], game, wait, at; u32 draws, runs; } before; static struct { u64 parts[S_PARTS], all, game, between; u32 draws, runs; } slowest;
extern unsigned shade_runs;
static void look_at_time(void) {
    u64 all = 0, d[S_PARTS], t = k_tb(), w = rsx_flip_waited - before.wait; for (int i = 0; i < S_PARTS; i++) { d[i] = part_time[i] - before.parts[i]; all += d[i]; before.parts[i] = part_time[i]; }
    d[S_SHOW] -= w < d[S_SHOW] ? w : d[S_SHOW]; all -= w < all ? w : all; if (before.at && t - before.at < 79800ull * 300 && all > slowest.all) { memcpy(slowest.parts, d, sizeof d); slowest.all = all; slowest.game = k_ran - before.game; slowest.between = t - before.at; slowest.draws = draws - before.draws; slowest.runs = shade_runs - before.runs; }
    before.game = k_ran; before.wait = rsx_flip_waited; before.at = t; before.draws = draws; before.runs = shade_runs;
}
static void start_top(void) {
    look_at_time();
    int fast = keeps_up(); next_frame(); part = 0; touching = 0; if (!set[S_FPS60] || !fast || rec.on) return;
    if (!rec.buf) { rec.buf = memalign(16, REC_WORDS * 4); if (!rec.buf || !interp_open()) k_fatal("no memory for 60 pictures a second"); }
    rec.on = rec.whole = 1; rec.n = rec.from = 0; rec.used = 0; interp_start(); forget(); vp_turn = ++vp_turns; vp_used = 0; target_set = 0;
}
static void gpu_soon(void);
// The game draws its picture twice, for two eyes, and its lists for the second one are as long as the first one's: half of all
// there is to read. A television shows one. They leave everything as the first one's did, so from their first draw on they are
// not read, and all is put back to how it was after the first eye. Every so often they are read after all, to see that it is so.
static struct { int from, good, skip, saw, next; u32 others, skipped, checked, wrong; } eye; static Pica eye_was __attribute__((aligned(16)));
static void eye_begin(void) { eye.skip = eye.saw = 0; eye.others = 0; eye.from = 1; if (eye.next) eye.next--; if (!eye.good && eye.next) { eye.from = 0; return; } eye_was = pica; }
static int eye_draw(void) {          // the second eye's first draw. 1: that was all of it
    if (eye.saw || !eye.from) return 0; eye.saw = 1; if (!eye.good || !eye.next || eye.others) return 0;
    u32 p = pica.prog_version, l = pica.light_version, f = pica.fog_version, own[3]; memcpy(own, pica.own, 12); u32 dirty = pica.light_dirty;
    pica = eye_was; for (int i = 0; i < 3; i++) pica.own[i] |= own[i]; pica.light_dirty |= dirty;        // new numbers, as they were counted on meanwhile
    if (p != pica.prog_version) pica.prog_version = p + 1; if (l != pica.light_version) { pica.light_version = l + 1; pica.light_dirty = 0xffffff; } if (f != pica.fog_version) pica.fog_version = f + 1;
    eye.skip = 1; eye.skipped++; pica_stop = 1; return 1;
}
static void eye_end(void) {
    int full = eye.from && eye.saw && !eye.skip; eye.skip = eye.from = 0; if (!full) return;
    eye.checked++; for (int i = 0x238; i < 0x23E; i++) eye_was.reg[i] = R[i];        // where a list goes on: of no use after it
    int what = memcmp(eye_was.reg, pica.reg, sizeof pica.reg) ? 1 : memcmp(eye_was.cf, pica.cf, sizeof pica.cf) ? 2 : memcmp(eye_was.prog, pica.prog, sizeof pica.prog + sizeof pica.swz) ? 3 : memcmp(eye_was.light, pica.light, sizeof pica.light + sizeof pica.fog) ? 4 : memcmp(eye_was.fixed, pica.fixed, sizeof pica.fixed) ? 5 : eye.others ? 6 : 0;
    if (what && eye.wrong++ < 8) { int r = 0; while (what == 1 && r < 0x2FF && eye_was.reg[r] == R[r]) r++; k_log("the second eye is read: it leaves %s behind (%x)", what == 1 ? "a register" : what == 2 ? "constants" : what == 3 ? "a program" : what == 4 ? "tables" : what == 5 ? "attributes" : "a picture of its own", what == 1 ? r : what == 6 ? eye.others : 0); }
    eye.good = !what; eye.next = what ? 120 : 45;
}
static void draw_it(int kind) {
    u32 count = kind == 2 ? pica.imm_n : R[0x228]; if (!ready || !count) return;
    if (soon.on) gpu_soon();
    into(S_TARGET); static u32 ids[912] __attribute__((aligned(16))); const u16 *list = 0; int what = OTHER, restart = 0; u32 half = R[0x43] & 0xffffff;
    if ((R[0x11E] & 0x7ff) == 240 && (R[0x11E] >> 12 & 0x3ff) == 399) what = half == 0x464000 ? TOUCH : half == 0x469000 ? touching ? TOUCH : TOP : OTHER;     // the stocked item is drawn on the touch screen as if on the upper one
    if (what == TOP && part == 2) start_top();
    if (part == 1 && what == OTHER) eye.others++;
    if (what == TOP && part == 1) { eye_draw(); return; }       // the other eye's picture: a television has no use for it
    if (what == TOUCH && !touching) {
        if (rec.on) { play_plain(); rec.on = 0; }
        touching = 1; if (!touch_c.mem) { make(&touch_c, 3, 240, 320, 1, 0, 1 << set[S_AA]); make(&touch_z, 4, 240, 320, 1, 1, 1 << set[S_AA]); }
        touch_begin(); touch_c.clear = touch_z.clear = 1; touch_c.clear_value = single ? 0xFF : 0; touch_z.clear_value = 0xffffff; target_set = 0;
    }
    // the vertices it reads
    u32 first = R[0x22A], n = count, ix = R[0x227], iva = 0; int wide = ix >> 31;
    if (kind == 1) {
        iva = pa_to_va(((R[0x200] & 0x1fffffff) << 3) + (ix & 0x7fffffff)); u32 lo, hi;
        list = index_read(iva, count, wide, &lo, &hi); if (!list) { k_log("a draw of %u corners is left out", count); dropped++; return; }
        if (count <= 900) index_words(ids, list, count);
        first = lo; n = hi - lo + 1;
    }
    float fix[2][4] = { { 0, 1, 0, 0 }, { 1, 0, 0, 0 } };
    into(S_FLAT); if (what == TOP && single && !top_draw(kind == 1 ? ids : 0, first, count, kind == 2, fix)) return;
    if (what == TOUCH) { int there = touch_draw(kind == 1 ? ids : 0, first, count, kind == 2, &restart); if (restart) { touch_c.clear = touch_z.clear = 1; } if (!there) return; }
    into(S_TARGET); draws++; rsx_room();
    int keep = rec.on && what != TOUCH; Kept *k = 0; IDraw *id = 0;
    u32 most = count * 2 + 32768 + 25 * 1024 + FP_WORDS * 4; if (kind == 2) most += count * 192; else { for (int l = 0; l < 12; l++) most += n * (R[0x205 + 3 * l] >> 16 & 255) + 256; most += n * 64; }
    if (keep && (rec.n == INTERP_MOST || rec.used + 8192 > REC_WORDS || !rsx_fits(most + (512 << 10)))) play_plain();
    if (keep) { k = &kept[rec.n]; id = interp_new(); if (!id) keep = 0; }
    if (keep) { rsx_aside(rec.buf + rec.used); k->at = rec.used; } keeping = keep;
    if (!bind_target(what)) goto lost;
    VpIn in[16]; if (kind == 2) { memset(in, 0, sizeof in); memset(attr, 0, sizeof attr); nattr = 0; } else read_layout(in);
    into(S_PROGRAMS); Fp *f = find_fp(); const FpKey *key = &fps[last_fp].k; Vp *v = find_vp(in, f->vary); if (f->bad || v->bad) goto lost;
    u32 bytes = f->words * 4 + 25 * 1024 + count * 2 + 4096; if (kind == 2) bytes += count * 192; else for (int l = 0; l < 12; l++) bytes += n * buffers[l].stride + 256;
    for (int a = 0; a < nattr; a++) if (attr[a].kind == 2) bytes += n * 16 + 128;
    rsx_reserve(bytes); into(S_TEXTURES); bind_textures(key->tex); into(S_TABLES); if (key->light || (key->buffer & 7) == 5) bind_tables(key); else state(NV40TCL_TEX_ENABLE(3), 0);
    into(S_SEND); static float num[FPN_COUNT][4] __attribute__((aligned(16))); fp_numbers(num, R); use_fp(f, num); use_vp(v); draw_state(what == TOUCH && single);
    float rest[6][4] = { { 0, 1, .5f, -1 }, { 0, 1, 0, 0 }, { 1, 0, 0, 0 }, { 0, 0, 2, 1 }, { 0, 0, 0, 1 }, { 128, -256, 0, 0 } };
    if (colour->turned) memcpy(rest[1], fix, sizeof fix); else { static const float plain[2][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 } }; memcpy(rest[1], plain, sizeof plain); }
    if (!keep) { constants(0, (const float (*)[4])pica.cf, 96); constants(VPC_K, (const float (*)[4])rest, 6); }
    into(S_VERTICES); u32 used = v->inputs, have = 0;
    if (kind == 2) {
        u32 at; u64 perm = R[0x2BB] | (u64)R[0x2BC] << 32; int m = (R[0x242] & 15) + 1; if (m > 12) m = 12; memcpy(rsx_ring(count * 192, &at), pica_imm, count * 192);
        for (int a = 0; a < m; a++) { int s = perm >> 4 * a & 15; if (used >> s & 1) { array(s, 1, at + 16 * a, 192, 4, 2); have |= 1u << s; } }
    } else { u64 t0 = k_tb(); send_vertices(first, n, used); spent_vertices += k_tb() - t0; for (int a = 0; a < nattr; a++) have |= 1u << attr[a].reg; }
    static const float none[4] = { 0, 0, 0, 1 }; for (int s = 0; s < 16; s++) if (!(used >> s & 1)) array(s, 0, 0, 0, 0, 0); else if (!(have >> s & 1)) constant_attribute(s, none);
    state(0x1738, 0); for (int i = 0; i < 3; i++) rsx_reg(NV40TCL_VTX_CACHE_INVALIDATE, 0);
    static const u8 prim[4] = { 5, 6, 7, 5 }; u32 mode = prim[R[0x25E] >> 8 & 3];
    if (kind == 1) {
        u32 at; index_send(rsx_ring(count * 2 + 16, &at), list, count, first);
        rsx_cmd(NV40TCL_VB_INDEX_BATCH_OFFSET, 2); rsx_word(at); rsx_word(1 << 4);
    }
    rsx_reg(NV40TCL_BEGIN_END, mode); u32 reg = kind == 1 ? NV40TCL_VB_INDEX_BATCH_DRAW : NV40TCL_VB_VERTEX_BATCH;
    for (u32 at = 0; at < count;) { u32 m = (count - at + 255) / 256; if (m > 1000) m = 1000; rsx_word(0x40000000 | m << 18 | reg); while (m--) { u32 q = count - at < 256 ? count - at : 256; rsx_word((q - 1) << 24 | at); at += q; } }
    rsx_reg(NV40TCL_BEGIN_END, 0);
    if (!keep) return;
    into(S_KEEP); keeping = 0; k->n = rsx_aside_end() - (rec.buf + rec.used); if (k->n > 7600) k_fatal("a draw of %u words", k->n);
    rec.used += k->n; rec.n++; memcpy(k->rest, rest, sizeof rest); k->cf = id->cf;
    memcpy(id->cf, pica.cf, sizeof id->cf); memcpy(id->own, pica.own, 12); memset(pica.own, 0, 12);
    id->key[0] = kind == 2 ? 0x10000 | R[0x2BA] : R[0x2BA] & 0xffff; id->key[1] = R[0x203]; id->key[2] = R[0x227]; id->key[3] = count; id->key[4] = R[0x80] & 7 ? R[0x85] : 0; id->key[5] = R[0x11D];
    id->depth = R[0x107] & 1; id->writes = R[0x107] >> 12 & 1; id->stencil = R[0x105] & 1; id->still = what == TOP && single && top_still(); return;
lost:
    dropped++; keeping = 0; if (keep) { rsx_aside_end(); interp_undo(); forget(); target_set = 0; }
}
static void draw(int kind) { draw_it(kind); into(S_READ); }
void pica_draw(int indexed) { draw(indexed); }
void pica_draw_imm(void) { draw(2); }
const uint32_t *pica_jump(uint32_t pa, uint32_t bytes) { u32 va = pa_to_va(pa); if (!va) return 0; return P(va); }
void gpu_list(const u32 *w, u32 va, u32 bytes) { lists++; part_from = k_tb(); part_now = S_READ; if (part == 1 && eye.skip) return; pica_list(w, va, bytes); if (ready) rsx_submit(); }

// ---- copies
enum { PLAIN, OVER /* the touch screen's layer */, PAINT /* the menu */ };
typedef struct { u32 offset, w, h, pitch, format; } Pic;
static void flat_state(int x, int y, int w, int h, int tw, int th, int how) {
    rsx_room(); rsx_reserve(8192); rsx_reg(NV40TCL_WAIT_FOR_IDLE, 0); rsx_reg(NV40TCL_TEX_CACHE_CTL, 1);
    state(NV40TCL_DEPTH_TEST_ENABLE, 0); state(NV40TCL_DEPTH_WRITE_ENABLE, 0); state(STENCIL_ON, 0); state(NV40TCL_COLOR_LOGIC_OP_ENABLE, 0); state(NV40TCL_CULL_FACE_ENABLE, 0); state(NV40TCL_COLOR_MASK, 0x01010101); state(NV40TCL_DEPTH_CONTROL, 1 << 4);
    state(NV40TCL_BLEND_ENABLE, how != PLAIN);
    if (how == OVER) { state(NV40TCL_BLEND_FUNC_SRC, 1); state(NV40TCL_BLEND_FUNC_SRC + 4, 0x302); } else if (how == PAINT) { state(NV40TCL_BLEND_FUNC_SRC, 0x302); state(NV40TCL_BLEND_FUNC_SRC + 4, 0x303); }
    if (how) state(NV40TCL_BLEND_EQUATION, 0x80068006);
    scissor(x, y, w, h); float v[8] = { tw * .5f, th * .5f, .5f, 0, tw * .5f, th * .5f, .5f, 0 }; viewport(v); for (int u = 1; u < 4; u++) state(NV40TCL_TEX_ENABLE(u), 0);
}
static void corners(const float *c, u32 n) {     // four of x, y, u, v to a piece
    u32 at; rsx_reserve(n * 16 + 128); memcpy(rsx_ring(n * 16, &at), c, n * 16); for (int i = 0; i < 16; i++) array(i, i == 0 || i == 8, at + (i ? 8 : 0), 16, 2, 2);
    state(0x1738, 0); for (int i = 0; i < 3; i++) rsx_reg(NV40TCL_VTX_CACHE_INVALIDATE, 0); rsx_reg(NV40TCL_BEGIN_END, 8); for (u32 i = 0; i < n; i += 256) rsx_reg(NV40TCL_VB_VERTEX_BATCH, (n - i < 256 ? n - i - 1 : 255) << 24 | i); rsx_reg(NV40TCL_BEGIN_END, 0);
}
static void quad(const Surf *s, float sx, float sy, float sw, float sh, int smooth, float x, float y, float w, float h, int tw, int th, int how, Fp *f, const float (*num)[4]) {   // part of a surface over part of the target
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y, x1 = x + w + .99f, y1 = y + h + .99f; if (x1 > tw) x1 = tw; if (y1 > th) y1 = th; if (x1 <= x0 || y1 <= y0) return;
    flat_state(x0, y0, x1 - x0, y1 - y0, tw, th, how);
    set_texture(0, s->offset, ARGB_ROWS, 1, s->pw * (s->samples > 1 ? 2 : 1), s->ph * (s->samples > 2 ? 2 : 1), s->pitch, 3 | 3 << 8 | 3 << 16, ON, (smooth || s->samples > 1 ? 2 << 24 | 2 << 16 : 1 << 24 | 1 << 16) | CONV);
    use_vp(&copy_vp); use_fp(f, num); float c[16];
    for (int i = 0; i < 4; i++) { float a = i == 1 || i == 2, b = i >= 2; c[4 * i] = (x + a * w) * 2 / tw - 1; c[4 * i + 1] = (y + b * h) * 2 / th - 1; c[4 * i + 2] = (sx + a * sw) / s->pw; c[4 * i + 3] = (sy + b * sh) / s->ph; }
    corners(c, 4);
}
void gpu_fill(u32 from, u32 to, u32 value, u32 control) {
    if (new_one(2, from, to, value, control)) k_log("fill %08x-%08x with %08x (%x)", from, to, value, control);
    if (to <= from) return;
    int k = control >> 8 & 3, hit = 0; if (k >= 2) { fills[nfills & 7].from = from; fills[nfills & 7].to = to; fills[nfills++ & 7].value = value; }
    for (int i = 0; i < nsurfs; i++) if (surfs[i].addr >= from && surfs[i].addr < to) { surfs[i].clear = 1; surfs[i].clear_value = value; hit = 1; }
    if (hit) return;
    if (k == 1) { for (u32 a = from; a + 3 <= to; a += 3) { wr8(a, value); wr8(a + 1, value >> 8); wr8(a + 2, value >> 16); } return; }
    if (!k) value = (value & 0xffff) | value << 16;
    for (u32 *p = P(from), *e = P(to); p < e; p++) *p = value;
}
static void take(const Surf *s, Surf *p, float x, float y, float w, float h, int smooth) { rsx_room(); set_target(p->offset, p->pitch, p->offset, p->pitch, p->pw, p->ph, 1); target_set = 0; quad(s, x, y, w, h, smooth, 0, 0, p->pw, p->ph, p->pw, p->ph, PLAIN, &copy_fp, 0); }
static Surf *picture(Surf *list, int i, u32 out, u32 w, u32 h, int turned) {
    Surf *p = &list[i]; if (p->mem && (p->w != w || p->h != h || p->turned != turned)) { retire(p->mem); p->mem = 0; }
    if (!p->mem) make(p, out, w, h, turned, 0, 1); p->addr = out; return p;
}
static void transfer(u32 in, u32 out, u32 id, u32 od, u32 flags) {
    if (new_one(in, out, id, od, flags)) k_log("transfer %08x (%ux%u) -> %08x (%ux%u) %08x", in, id & 0xffff, id >> 16, out, od & 0xffff, od >> 16, flags);
    Surf *s = inside(in); u32 w = od & 0xffff, h = od >> 16; if (touching && w == 240 && h == 320) s = &touch_c; if (!ready || !s || !w || !h) return;
    int across = flags >> 24 & 3 ? 2 : 1, down = (flags >> 24 & 3) == 2 ? 2 : 1, touch_one = 0; w /= across; h /= down; u32 row = s == &touch_c ? 0 : (in - s->addr) / (s->w * 4);
    if (s == &touch_c) { touch_end(); touching = 0; part = 2; touch_one = 1; }
    else if (s->turned && s->h == 400 && w == 240) {
        if (h == 400 && part == 1) { part = 2; eye_end(); return; }                                    // the other eye's
    }
    int i = 0; while (i < npics && pics[i].addr != out) i++;
    if (i == npics) { if (npics == 16) { play_plain(); rsx_finish(); for (int k = 0; k < npics; k++) { rsx_free(pics[k].mem); if (mids[k].mem) rsx_free(mids[k].mem); } memset(pics, 0, sizeof pics); memset(mids, 0, sizeof mids); npics = i = 0; } npics++; }
    Surf *p = picture(pics, i, out, w, h, s->turned); float x = s->turned ? row * s->fx : 0, y = s->turned ? 0 : row * s->fy, sw = s->turned ? h * down * s->fx : w * across * s->fx, sh = s->turned ? w * across * s->fy : h * down * s->fy; mids[i].ready = 0;
    int top = s->turned && h == 400 && !touch_one;
    if (rec.on && !top) play_plain();
    else if (rec.on) {                  // all of the upper screen's draws are there
        u64 t0 = k_tb(); int same = interp_match(); spent_match += k_tb() - t0; int two = same && rec.whole && top && rec.n, n = rec.n; rec.on = 0; if (!rec.whole) interp_forget();
        static int more = -1; if (more < 0) { more = 0; FILE *f = fopen("/dev_hdd0/game/SM3LPS301/USRDIR/debug/slower.txt", "r"); if (f) { if (fscanf(f, "%d", &more) != 1 || more < 0 || more > 100) more = 0; fclose(f); k_log("a picture between takes %d ms longer, as asked", more); } }
        if (two && more) sysUsleep(more * 1000);     // to try this out where everything is fast
        into(S_MIDDLE); if (two) { play(1); take(s, picture(mids, i, out, w, h, 1), x, y, sw, sh, across > 1); mids[i].ready = 1; between++; }
        into(S_AGAIN); rec.n = n; play(0); into(S_COPIES); rec.n = 0; rec.used = 0; vp_turn = ++vp_turns; vp_used = 0; forget(); fixed_state();
    }
    if (s->clear) { Surf *c = colour, *z = zeta; Surf none = { 0 }; colour = s; zeta = &none; rsx_room(); set_target(s->offset, s->pitch, s->offset, s->pitch, s->pw, s->ph, s->samples); clear(); colour = c; zeta = z; }
    take(s, p, x, y, sw, sh, across > 1); if (touch_one) p->touch = touch; if (top) { p->hud = hud_seen(); if (part != 1) { part = 1; eye_begin(); } }
}
void gpu_transfer(u32 in, u32 out, u32 id, u32 od, u32 flags) { part_from = k_tb(); part_now = S_COPIES; transfer(in, out, id, od, flags); into(S_READ); }
// What never changes. Showing a frame puts the RSX's registers back to the system's defaults, so nothing sent before it
// counts any more (programs and their numbers stay).
static void fixed_state(void) {
    rsx_room(); memset(known, 0, sizeof known); target_set = 0;
    state(NV40TCL_TRANSFORM_TIMEOUT, 0x0030FFFF);      // 48 temporaries to a vertex program, as ours use more than 32 (vp.c)
    for (int i = 0; i < 10; i++) state(NV40TCL_TEX_COORD_CONTROL(i), 0);
    for (int i = 0; i < 8; i++) { rsx_cmd(NV40TCL_VIEWPORT_CLIP_HORIZ(i), 2); rsx_word(4095u << 16); rsx_word(4095u << 16); }
    rsx_cmd(NV40TCL_DEPTH_RANGE, 2); rsx_word(fbits(0)); rsx_word(fbits(1)); state(NV40TCL_SHADE_MODEL, 0x1D01); state(NV40TCL_MRT_COLOR_MASK, 0); state(NV40TCL_ALPHA_TEST_ENABLE, 0); state(STENCIL_TWO_SIDED, 0); state(STENCIL_ON, 0);
    state(NV40TCL_DITHER_ENABLE, 0); state(NV40TCL_TWO_SIDE_LIGHT_EN, 0); state(NV40TCL_POLYGON_OFFSET_FILL_ENABLE, 0); state(NV40TCL_CLIP_PLANE_ENABLE, 0); state(NV40TCL_FRONT_FACE, 0x900);
    for (int i = 0; i < 16; i++) state(NV40TCL_VTXFMT(i), 2);
}
int hud_on; static u32 last_top, last_bottom; static int lines, smooth_edges, two; static float dimmed;
static float colours[5][4];                     // three rows, then what is added: where alpha is 0, and for alpha
static const float (*look(int layer))[4] {
    float b = set[S_BRIGHT] / 100.f, c = set[S_CONTRAST] / 100.f, s = set[S_COLOUR] / 100.f, k = b * c; static const float lum[3] = { .299f, .587f, .114f };
    for (int r = 0; r < 3; r++) for (int i = 0; i < 3; i++) colours[r][i] = k * (lum[i] * (1 - s) + (r == i ? s : 0));
    for (int i = 0; i < 3; i++) { colours[3][i] = .5f * (1 - c); colours[4][i] = layer ? -.5f * (1 - c) : 0; } return (const float (*)[4])colours;
}
static void piece(const Surf *t, const float *b, float x, float y, float h, float squash, float top) {     // x -1 left, 0 middle, 1 right edge; y the same down
    float W = rsx_w, H = rsx_h, bh = b[1] - b[0], bw = b[3] - b[2]; if (!(bh > .01f && bw > .01f)) return;
    float w = h * (bw * 320) / (bh * 240), edge = .0082f * H, px = x < 0 ? edge : x > 0 ? W - edge - w : (W - w) / 2, py = y < 0 ? edge : H - edge - h;
    quad(t, (1 - b[3]) / 2 * t->pw, (1 - b[1]) / 2 * t->ph, bw / 2 * t->pw, bh / 2 * t->ph, 1, px, top + py * squash, w, h * squash, W, H, OVER, &show_fp, look(1));
}
static void paint_menu(float top, float squash) {
    static Pic atlas; static void *mem; int n = 0; if (!menu_paint(&n) || !n) return;
    if (!mem) { mem = room(MENU_TEXTURE * MENU_TEXTURE * 4, &atlas.offset); if (!mem) return; menu_texture(mem); }
    float W = rsx_w, H = rsx_h; flat_state(0, 0, W, H, W, H, PAINT); set_texture(0, atlas.offset, ARGB_ROWS, 1, MENU_TEXTURE, MENU_TEXTURE, MENU_TEXTURE * 4, 3 | 3 << 8 | 3 << 16, ON, 2 << 24 | 2 << 16 | CONV); use_vp(&copy_vp);
    static float c[MENU_PIECES * 16]; float col[1][4];
    for (int i = 0; i < n;) {
        int j = i; for (; j < n && menu_pieces[j].colour == menu_pieces[i].colour && j - i < 512; j++) { const MenuPiece *q = &menu_pieces[j]; for (int k = 0; k < 4; k++) { int a = k == 1 || k == 2, b = k >= 2; float *o = &c[(j - i) * 16 + 4 * k]; o[0] = (a ? q->x1 : q->x0) / 640 - 1; o[1] = (top + (b ? q->y1 : q->y0) / 720 * H * squash) * 2 / H - 1; o[2] = (a ? q->u1 : q->u0) / MENU_TEXTURE; o[3] = (b ? q->v1 : q->v0) / MENU_TEXTURE; } }
        u32 v = menu_pieces[i].colour; col[0][0] = (v >> 16 & 255) / 255.f; col[0][1] = (v >> 8 & 255) / 255.f; col[0][2] = (v & 255) / 255.f; col[0][3] = (v >> 24) / 255.f; rsx_room(); rsx_reserve(8192 + (j - i) * 64); use_fp(&ui_fp, (const float (*)[4])col); corners(c, (j - i) * 4); i = j;
    }
}
static void compose_it(u32 top_at, u32 bottom_at, int middle) {
    const Surf *a = 0, *b = 0; for (int i = 0; i < npics; i++) { if (pics[i].addr == top_at && pics[i].mem) a = middle && mids[i].ready ? &mids[i] : &pics[i]; if (pics[i].addr == bottom_at && pics[i].mem) b = &pics[i]; }
    int hud = 0; for (int i = 0; i < npics; i++) if (pics[i].addr == top_at) hud = pics[i].hud;
    rsx_room(); float W = rsx_w, H = rsx_h, squash = set[S_SHAPE] ? .75f : 1, top = H * (1 - squash) / 2; set_target(rsx_back(), rsx_pitch, rsx_back(), rsx_pitch, W, H, 1); target_set = 0;
    scissor(0, 0, W, H); state(NV40TCL_COLOR_MASK, 0x01010101); rsx_reg(NV40TCL_CLEAR_VALUE_COLOR, 0); rsx_reg(NV40TCL_CLEAR_BUFFERS, 0xF0);
    if (!single) {                      // both side by side: the upper one 7 parts of 10 of the width, the lower one the rest
        float tw = W * .7f, th = tw * .6f, bw = W - tw, bh = bw * .75f, mid = H / 2 + th * squash / 2;
        if (a) quad(a, 0, 0, a->pw, a->ph, 1, 0, mid - th * squash, tw, th * squash, W, H, PLAIN, &show_fp, look(0)); if (b) quad(b, 0, 0, b->pw, b->ph, 1, tw, mid - bh * squash, bw, bh * squash, W, H, PLAIN, &show_fp, look(0));
    } else {
        int panel = b && b->touch.kind == SCREEN_MENU; float want = panel ? set[S_DIM] / 100.f : 0; dimmed += (want - dimmed) * .25f; if (dimmed < .01f) dimmed = 0;
        if (a) { const float (*l)[4] = look(0); for (int i = 0; i < 4; i++) for (int c = 0; c < 3; c++) colours[i][c] *= 1 - dimmed; quad(a, 0, 0, a->pw, a->ph, 0, 0, top, W, H * squash, W, H, PLAIN, &show_fp, l); }
        if (panel) { float h = H * set[S_MENU_SIZE] / 100, w = h * 4 / 3; quad(b, 0, 0, b->pw, b->ph, 1, (W - w) / 2, top + (H - h) / 2 * squash, w, h * squash, W, H, OVER, &show_fp, look(1)); }
        else if (b && b->touch.kind == SCREEN_HUD && hud) {
            float h = .12115f * H * set[S_HUD_SIZE] / 100; static const signed char at[4][2] = { { 0, -1 }, { -1, 1 }, { 1, 1 }, { 0, 1 } }; int i = set[S_HUD_ITEM]; const Touch *t = &b->touch;
            if (i) piece(b, t->box[HUD_ITEM], at[i - 1][0], at[i - 1][1], h, squash, top);
            float up = 0; if (i == 2) up = h; if (set[S_HUD_NAME]) piece(b, t->box[HUD_NAME], -1, 1, h, squash, top - up * squash); up = i == 4 ? h : 0; if (set[S_HUD_MEDALS]) piece(b, t->box[HUD_MEDALS], 0, 1, h, squash, top - up * squash); up = i == 3 ? h : 0; if (set[S_HUD_LIVES]) piece(b, t->box[HUD_LIVES], 1, 1, h, squash, top - up * squash);
        }
    }
    hud_on = single && b && b->touch.kind == SCREEN_HUD && hud; paint_menu(top, squash); rsx_show(); fixed_state(); shows++;
}
static void compose(u32 top_at, u32 bottom_at, int middle) { u32 p = part_now; into(S_SHOW); compose_it(top_at, bottom_at, middle); into(p); }
static Surf *const lone[] = { &touch_c, &touch_z };
static void settle(void) {                      // what the player set since
    int l = set[S_LINES] ? 1080 : 720; if (lines == l && smooth_edges == set[S_AA] && two == set[S_TWO_SCREENS]) return; if (menu_open) return;     // the game waits behind the options and could not fill new pictures
    play_plain(); rec.on = 0; rec.n = 0; rsx_finish(); for (int i = 0; i < nsurfs; i++) rsx_free(surfs[i].mem); for (int i = 0; i < npics; i++) { rsx_free(pics[i].mem); if (mids[i].mem) rsx_free(mids[i].mem); }
    for (int i = 0; i < 2; i++) if (lone[i]->mem) { rsx_free(lone[i]->mem); lone[i]->mem = 0; }
    memset(pics, 0, sizeof pics); memset(mids, 0, sizeof mids); nsurfs = npics = 0; colour = zeta = 0; target_set = 0; interp_forget(); part = 2; touching = 0;
    if (lines != l) rsx_mode(l); lines = l; smooth_edges = set[S_AA]; two = set[S_TWO_SCREENS]; single = !two; fixed_state();
}
static void aside(void (*fn)(void)) {           // the television's picture is put together while the next frame's draws are kept
    static struct { u32 value[2048]; u8 known[2048]; } b; int on = rec.on; u32 used = vp_used, turn = vp_turn; int t = target_set; Surf *c = colour, *z = zeta;
    if (on) { memcpy(b.value, value, sizeof value); memcpy(b.known, known, sizeof known); forget(); vp_turn = ++vp_turns; vp_used = 0; }
    fn(); if (!on || !rec.on) return;
    memcpy(value, b.value, sizeof value); memcpy(known, b.known, sizeof known); vp_used = used; vp_turn = turn; target_set = t; colour = c; zeta = z;
}
static void show_soon(void) { compose(soon.top, soon.bottom, 0); }
static void show_now(void) { int m = 0; for (int i = 0; i < npics; i++) m |= pics[i].addr == last_top && mids[i].ready; compose(last_top, last_bottom, 1); soon.on = m; soon.top = last_top; soon.bottom = last_bottom; }
static void gpu_soon(void) { if (rsx_flipping()) return; part_from = k_tb(); soon.on = 0; aside(show_soon); }
void gpu_redraw(void) { if (!ready || soon.on || !last_top) return; part_from = k_tb(); settle(); if (rec.on) { play_plain(); rec.on = 0; interp_forget(); } else next_frame(); soon.top = last_top; soon.bottom = last_bottom; show_soon(); }
int gpu_waits(void) { if (ready && soon.on) gpu_soon(); return soon.on; }
void gpu_show(u32 top, u32 bottom) { if (!ready) return; part_from = k_tb(); settle(); static int stuck, held; if (!touching) held = 0; else if (++held > 3) { touching = held = 0; part = 2; } if (part != 1) stuck = 0; else if (++stuck > 1) part = 2; last_top = top; last_bottom = bottom; soon.on = 0; aside(show_now); }
void gpu_status(void) { k_log("drawing: %u lists, %u draws, %u left out, %u shown, %u between, %u textures of %u KB, %u decoded, %u vertices the slow way, %d + %d programs, %u written", lists, draws, dropped, shows, between, textures, texture_bytes >> 10, decodes, slow, nvps, nfps, rsx_programs); hd_status(); }
u32 gpu_shows(void) { return shows; }
void gpu_worked(u64 t) { worked += t; }
static void tell_slowest(void);
void gpu_times(void) {        // where the time of the last ten seconds went, for each picture of the game
    static u64 was[9]; static u32 f0, s0, d0; u64 v[9] = { k_tb(), k_ran, worked, rsx_waited, rsx_flip_waited, spent_match, spent_marks, spent_vertices, sent_bytes }; u32 f = frame - f0, s = shows - s0, d = draws - d0; float ms[9];
    for (int i = 0; i < 9; i++) { ms[i] = f ? (v[i] - was[i]) / 79800.f / f : 0; was[i] = v[i]; } f0 = frame; s0 = shows; d0 = draws; if (!f) return;
    tell_slowest(); k_log("time: %u pictures of the game, %u shown, at %d lines%s; for each %.1f ms: the game's code %.1f, drawing %.1f (waiting for the RSX %.1f, for the screen %.1f, comparing frames %.1f, looking at textures %.1f, vertices %.1f), %u draws, %u KB of vertices", f, s, lines, smooth_edges ? " with smooth edges" : "", ms[0], ms[1], ms[2], ms[3], ms[4], ms[5], ms[6], ms[7], d / f, (u32)(ms[8] * 79800 / 1024));
    static u64 then[S_PARTS]; static u32 t0, k0, r0, p0, c0; float q[S_PARTS]; extern unsigned shade_runs, shade_kept, shade_deep, shade_corners; for (int i = 0; i < S_PARTS; i++) { q[i] = (part_time[i] - then[i]) / 79800.f / f; then[i] = part_time[i]; }
    k_log("drawing: commands %.1f, target %.1f, programs %.1f, textures %.1f, tables %.1f (%u sent), numbers %.1f, vertices %.1f, kept %.1f, again %.1f, between %.1f, copies %.1f, show %.1f; flat draws %.1f: %.1f known, %.1f worked out (%.0f corners; most %u of %u, texture %x, depth %.1f to %.1f %d), %.1f not flat", q[0], q[1], q[2], q[3], q[4], (tables_sent - t0) / f, q[5], q[6], q[7], q[8], q[9], q[10], q[11], q[12], (float)(shade_kept - k0) / f, (float)(shade_runs - r0) / f, (float)(shade_corners - c0) / f, shade_most.n, shade_most.range, shade_most.dim, shade_most.w0, shade_most.w1, shade_most.front, (float)(shade_deep - p0) / f); t0 = tables_sent; k0 = shade_kept; r0 = shade_runs; p0 = shade_deep; c0 = shade_corners; shade_most.n = 0;
}
static void tell_slowest(void) {
    float q[S_PARTS]; for (int i = 0; i < S_PARTS; i++) q[i] = slowest.parts[i] / 79800.f; if (!slowest.all) return;
    k_log("slowest: %.1f ms after the one before, drawing %.1f, the game's code %.1f, %u draws; commands %.1f, target %.1f, programs %.1f, textures %.1f, tables %.1f, numbers %.1f, vertices %.1f, again %.1f, between %.1f, copies %.1f, show %.1f, flat draws %.1f (%u worked out); second eye: %u left out, %u looked at, %u not the same",
        slowest.between / 79800.f, slowest.all / 79800.f, slowest.game / 79800.f, slowest.draws, q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[8], q[9], q[10], q[11], q[12], slowest.runs, eye.skipped, eye.checked, eye.wrong); memset(&slowest, 0, sizeof slowest);
}
void gpu_init(void) {
    if (!rsx_open()) { k_log("the RSX did not open"); return; }
    vp_copy(&building_vp); take_vp(&copy_vp, &building_vp); fp_copy(&building_fp); take_fp(&copy_fp, &building_fp); fp_show(&building_fp); take_fp(&show_fp, &building_fp); fp_paint(&building_fp); take_fp(&ui_fp, &building_fp);
    lines = 720; two = set[S_TWO_SCREENS]; single = !two; smooth_edges = set[S_AA]; fixed_state(); ready = 1; hd_start(); settle();
}
void gpu_copy(u32 in, u32 out, u32 size, u32 ig, u32 og) {
    if (new_one(in, out, size, ig, og)) k_log("copy %08x -> %08x %x bytes %08x %08x", in, out, size, ig, og);
    u32 iw = (ig & 0xffff) * 16, is = (ig >> 16) * 16, ow = (og & 0xffff) * 16, os = (og >> 16) * 16;
    if (!iw || !ow) { g_copy(out, in, size); return; }
    for (u32 ir = iw, orr = ow; size;) { u32 n = ir < orr ? ir : orr; if (n > size) n = size; g_copy(out, in, n); size -= n; in += n; out += n; ir -= n; orr -= n; if (!ir) { in += is; ir = iw; } if (!orr) { out += os; orr = ow; } }
}
