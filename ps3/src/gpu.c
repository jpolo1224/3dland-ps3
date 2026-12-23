// The 3DS's drawing on the RSX: its buffers, textures, state and draws. Programs come from vp.c and fp.c, textures from
// tex.c. The 3DS's screens stand on their side in its memory; here they are upright, with SCALE pixels to one of its own.
#include "g3.h"
#include "pica.h"
#include "rsx.h"
#include "vp.h"
#include "fp.h"
#include "tex.h"
#include <malloc.h>
#include <math.h>
#include <rsx/nv40.h>
enum { SCALE = 3 };
enum { STENCIL_ON = 0x328, STENCIL_MASK = 0x32C, STENCIL_TWO_SIDED = 0x348 };     // nv40.h has these two sides the wrong way round
static u32 seen[128][5]; static int nseen;
static int new_one(u32 a, u32 b, u32 c, u32 d, u32 e) {
    for (int i = 0; i < nseen; i++) if (seen[i][0] == a && seen[i][1] == b && seen[i][2] == c && seen[i][3] == d && seen[i][4] == e) return 0;
    if (nseen < 128) { u32 v[5] = { a, b, c, d, e }; memcpy(seen[nseen++], v, 20); return 1; }
    return 0;
}
#define R pica.reg
static u32 lists, draws, dropped, shows, textures, texture_bytes, decodes, slow; static int ready;
static inline u32 fbits(float f) { union { float f; u32 u; } x = { f }; return x.u; }
static u32 hash(const u32 *w, u32 n) { u32 h = 2166136261u; while (n--) h = (h ^ *w++) * 16777619u; return h ^ h >> 15; }

// ---- registers, sent when they change
static u32 value[2048]; static u8 known[2048];
static void state(u32 reg, u32 v) { u32 i = reg >> 2; if (known[i] && value[i] == v) return; known[i] = 1; value[i] = v; rsx_reg(reg, v); }
static float sent[VPC_COUNT][4]; static u8 sent_known[VPC_COUNT];
static void constants(u32 first, const float (*v)[4], u32 n) {
    for (u32 i = 0; i < n;) {
        if (sent_known[first + i] && !memcmp(sent[first + i], v[i], 16)) { i++; continue; }
        u32 m = 0; while (m < 8 && i + m < n && !(sent_known[first + i + m] && !memcmp(sent[first + i + m], v[i + m], 16))) { memcpy(sent[first + i + m], v[i + m], 16); sent_known[first + i + m] = 1; m++; }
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
typedef struct { u32 *w; FpPatch *patch; u32 words, patches, regs, vary, offset, turn; int kill, bad; float (*num)[4]; } Fp;
static u32 vp_used, vp_turn = 1;
static void take_vp(Vp *v, const VpCode *c) { v->bad = c->why != 0; v->n = c->n; v->inputs = c->inputs; v->outputs = c->outputs; v->w = malloc(c->n * 16 + 16); memcpy(v->w, c->w, c->n * 16); }
static void take_fp(Fp *f, const FpCode *c) {
    f->bad = c->why != 0; f->words = c->n; f->patches = c->patches; f->regs = c->regs; f->vary = c->vary; f->kill = c->kill;
    f->w = malloc(c->n * 4 + 16); memcpy(f->w, c->w, c->n * 4); f->patch = malloc(c->patches * sizeof(FpPatch) + 4); memcpy(f->patch, c->patch, c->patches * sizeof(FpPatch)); f->num = malloc(c->patches * 16 + 16);
}
static void use_vp(Vp *v) {
    if (v->turn != vp_turn) {
        if (vp_used + v->n > 512) { vp_used = 0; vp_turn++; }
        rsx_reg(NV40TCL_VP_UPLOAD_FROM_ID, vp_used);
        for (u32 i = 0; i < v->n; i += 8) { u32 m = v->n - i < 8 ? v->n - i : 8; rsx_cmd(NV40TCL_VP_UPLOAD_INST(0), m * 4); memcpy(rsx_at, v->w[i], m * 16); rsx_at += m * 4; }
        v->at = vp_used; v->turn = vp_turn; vp_used += v->n;
    }
    state(NV40TCL_VP_START_FROM_ID, v->at); state(NV40TCL_VP_ATTRIB_EN, v->inputs); state(NV40TCL_VP_RESULT_EN, v->outputs);
}
static void use_fp(Fp *f, const float (*num)[4]) {
    int same = f->turn == rsx_turn; for (u32 i = 0; same && i < f->patches; i++) same = !memcmp(f->num[i], num[f->patch[i].id], 16);
    if (!same) {
        u32 *to = rsx_ring(f->words * 4, &f->offset); memcpy(to, f->w, f->words * 4);
        for (u32 i = 0; i < f->patches; i++) { const float *n = num[f->patch[i].id]; memcpy(f->num[i], n, 16); for (int c = 0; c < 4; c++) { u32 b = fbits(n[c]); to[f->patch[i].word + c] = b << 16 | b >> 16; } }
        f->turn = rsx_turn;
    }
    rsx_reg(NV40TCL_FP_ADDRESS, f->offset | NV40TCL_FP_ADDRESS_DMA0);      // always: that is when the RSX reads it again
    state(NV40TCL_FP_CONTROL, f->regs << 24 | 1 << 10 | 0x40 | (f->kill ? NV40TCL_FP_CONTROL_KIL : 0));
}
#define VPS 256
typedef struct { u32 k[20]; VpIn in[16]; } VpKey;
static struct { VpKey k; u32 h; Vp v; } vps[VPS]; static int nvps, last_vp;
static struct { FpKey k; u32 h; Fp f; } fps[512]; static int nfps, last_fp;
static Vp copy_vp; static Fp copy_fp; static FpCode building_fp; static VpCode building_vp;
static Vp *find_vp(const VpIn in[16], u32 want) {
    static u32 version = ~0u, code; if (version != pica.prog_version) { version = pica.prog_version; code = hash(pica.prog, 4096) ^ hash(pica.swz, 128) * 31; }
    VpKey k; memset(&k, 0, sizeof k); k.k[0] = code; k.k[1] = R[0x2BA] & 0xffff; k.k[2] = R[0x2B0] & 0xffff; memcpy(k.k + 3, &R[0x2B1], 16); k.k[7] = R[0x4F] & 7; memcpy(k.k + 8, &R[0x50], 28); k.k[15] = R[0x2BD]; k.k[16] = want; memcpy(k.in, in, sizeof k.in);
    if (nvps && !memcmp(&vps[last_vp].k, &k, sizeof k)) return &vps[last_vp].v;
    u32 h = hash((u32 *)&k, sizeof k / 4); for (int i = 0; i < nvps; i++) if (vps[i].h == h && !memcmp(&vps[i].k, &k, sizeof k)) { last_vp = i; return &vps[i].v; }
    if (nvps == VPS) { for (int i = 0; i < nvps; i++) free(vps[i].v.w); nvps = 0; k_log("too many vertex programs: starting over"); memset(vps, 0, sizeof vps); }
    int i = last_vp = nvps++; vps[i].k = k; vps[i].h = h; vp_build(&building_vp, pica.prog, pica.swz, R, want, in); take_vp(&vps[i].v, &building_vp);
    k_log("vertex program %d: entry %x, %d instructions%s%s", i, k.k[1], building_vp.n, building_vp.why ? ", not possible: " : "", building_vp.why ? building_vp.why : ""); return &vps[i].v;
}
static Fp *find_fp(void) {
    FpKey k; fp_key(&k, R); if (nfps && !memcmp(&fps[last_fp].k, &k, sizeof k)) return &fps[last_fp].f;
    u32 h = hash((u32 *)&k, sizeof k / 4); for (int i = 0; i < nfps; i++) if (fps[i].h == h && !memcmp(&fps[i].k, &k, sizeof k)) { last_fp = i; return &fps[i].f; }
    if (nfps == 512) { for (int i = 0; i < nfps; i++) { free(fps[i].f.w); free(fps[i].f.patch); free(fps[i].f.num); } nfps = 0; k_log("too many pixel programs: starting over"); memset(fps, 0, sizeof fps); }
    int i = last_fp = nfps++; fps[i].k = k; fps[i].h = h; fp_build(&building_fp, &k); take_fp(&fps[i].f, &building_fp);
    k_log("pixel program %d: %d words, %d registers, lights %u%s%s", i, building_fp.n, building_fp.regs, k.light ? k.n + 1 : 0, building_fp.why ? ", not possible: " : "", building_fp.why ? building_fp.why : ""); return &fps[i].f;
}

// ---- textures
#define TEXS 1024
typedef struct { u32 va, fmt, w, h, levels, mark, checked, drawn, offset, bytes; void *mem; } Tex;
static Tex texs[TEXS]; static int ntexs; static struct { void *p; u32 when; } old[256]; static int nold;
static void retire(void *p) { if (!p) return; if (nold == 256) { rsx_finish(); for (int i = 0; i < nold; i++) rsx_free(old[i].p); nold = 0; } old[nold].p = p; old[nold++].when = shows; }
static void free_old(void) { int n = 0; for (int i = 0; i < nold; i++) if (shows - old[i].when > 3) rsx_free(old[i].p); else old[n++] = old[i]; nold = n; }
static u32 mark_of(u32 va, u32 bytes) { const u32 *w = P(va & ~3u); u32 n = bytes / 4; if (n <= 2048) return hash(w, n); u32 h = 2166136261u, step = n / 1024 | 1; for (u32 i = 0; i < n; i += step) h = (h ^ w[i]) * 16777619u; return h; }
static void *room(u32 bytes, u32 *offset) {
    void *p = rsx_alloc(bytes, offset); if (p) return p;
    k_log("graphics memory is full: %u textures, %u MB", textures, texture_bytes >> 20);
    for (int age = 120; !p && age >= 0; age = age > 8 ? age / 4 : age - 4) {
        rsx_finish(); for (int i = 0; i < nold; i++) rsx_free(old[i].p); nold = 0;
        for (int i = 0; i < ntexs; i++) if (texs[i].mem && (int)(shows - texs[i].drawn) > age) { rsx_free(texs[i].mem); texs[i].mem = 0; textures--; texture_bytes -= texs[i].bytes; }
        p = rsx_alloc(bytes, offset);
    }
    return p;
}
static Tex *find_tex(u32 va, u32 fmt, u32 w, u32 h, u32 levels) {
    Tex *t = 0, *spare = 0; for (int i = 0; i < ntexs; i++) { Tex *q = &texs[i]; if (q->va == va && q->fmt == fmt && q->w == w && q->h == h && q->levels == levels) { t = q; break; } if (!q->mem && !spare) spare = q; }
    if (!t) { if (ntexs < TEXS) t = &texs[ntexs++]; else if (spare) t = spare; else { t = texs; for (int i = 1; i < ntexs; i++) if (texs[i].drawn < t->drawn) t = &texs[i]; retire(t->mem); textures--; texture_bytes -= t->bytes; } memset(t, 0, sizeof *t); t->va = va; t->fmt = fmt; t->w = w; t->h = h; t->levels = levels; }
    t->drawn = shows; if (t->mem && t->checked == shows + 1) return t;
    u32 src = 0, texels = 0; for (u32 l = 0; l < levels; l++) { src += (w >> l) * (h >> l) * tex_bits[fmt] / 8; texels += (w >> l) * (h >> l); }
    t->checked = shows + 1; u32 m = mark_of(va, src); if (t->mem && t->mark == m) return t;
    if (t->mem) { retire(t->mem); textures--; texture_bytes -= t->bytes; }      // the RSX may still read the one before
    t->mark = m; t->bytes = texels * 4; t->mem = room(t->bytes, &t->offset); if (!t->mem) return 0;
    textures++; texture_bytes += t->bytes; decodes++;
    static u32 *buf; static u32 have; if (have < t->bytes) { free(buf); buf = memalign(128, t->bytes); have = buf ? t->bytes : 0; if (!buf) k_fatal("no memory for a texture of %u bytes", t->bytes); }
    u32 *to = buf; for (u32 l = 0; l < levels; l++) { tex_decode(to, va, fmt, w >> l, h >> l); to += (w >> l) * (h >> l); va += (w >> l) * (h >> l) * tex_bits[fmt] / 8; }
    memcpy(t->mem, buf, t->bytes); rsx_reg(NV40TCL_TEX_CACHE_CTL, 1); return t;
}
static void set_texture(int u, u32 offset, u32 format, u32 levels, u32 w, u32 h, u32 pitch, u32 wrap, u32 control, u32 filter) {
    state(NV40TCL_TEX_OFFSET(u), offset); state(NV40TCL_TEX_FORMAT(u), levels << 16 | format << 8 | 2 << 4 | 1 << 3 | 1); state(NV40TCL_TEX_WRAP(u), wrap); state(NV40TCL_TEX_ENABLE(u), control);
    state(NV40TCL_TEX_SWIZZLE(u), 0xAAE4); state(NV40TCL_TEX_FILTER(u), filter); state(NV40TCL_TEX_SIZE0(u), w << 16 | h); state(NV40TCL_TEX_SIZE1(u), 1 << 20 | pitch);
}
enum { ARGB = 0x85, ARGB_ROWS = 0xA5, ON = 1u << 31, CONV = 1 << 13 };

// ---- what the 3DS draws into, and the pictures it takes from there
typedef struct { u32 addr, w, h; int turned, depth; void *mem; u32 offset, pitch, pw, ph; int clear; u32 clear_value; } Surf;
static Surf surfs[24], pics[16]; static int nsurfs, npics; static Surf *colour, *zeta; static int target_set;
static struct { u32 from, to, value; } fills[8]; static u32 nfills;
static int make(Surf *s, u32 addr, u32 w, u32 h, int turned, int depth) {
    memset(s, 0, sizeof *s); s->addr = addr; s->w = w; s->h = h; s->turned = turned; s->depth = depth; s->pw = (turned ? h : w) * SCALE; s->ph = (turned ? w : h) * SCALE; s->pitch = (s->pw * 4 + 63) & ~63u;
    s->mem = room(s->pitch * ((s->ph + 63) & ~63u), &s->offset); if (!s->mem) k_fatal("no graphics memory for a buffer of %u x %u", s->pw, s->ph); return 1;
}
static Surf *surface(u32 addr, u32 w, u32 h, int depth) {
    for (int i = 0; i < nsurfs; i++) if (surfs[i].addr == addr && surfs[i].w == w && surfs[i].h == h && surfs[i].depth == depth) return &surfs[i];
    if (nsurfs == 24) { rsx_finish(); for (int i = 0; i < nsurfs; i++) rsx_free(surfs[i].mem); nsurfs = 0; colour = zeta = 0; k_log("too many buffers: starting over"); }
    Surf *s = &surfs[nsurfs++]; make(s, addr, w, h, w == 240 && (h == 400 || h == 320), depth); s->clear = 1; s->clear_value = depth ? 0xffffff : 0;
    for (u32 i = nfills > 8 ? nfills - 8 : 0; i < nfills; i++) if (fills[i & 7].from <= addr && addr < fills[i & 7].to) s->clear_value = fills[i & 7].value;
    k_log("buffer %08x: %u x %u%s", addr, w, h, depth ? ", depth" : ""); return s;
}
static Surf *inside(u32 va) { for (int i = nsurfs - 1; i >= 0; i--) if (!surfs[i].depth && va >= surfs[i].addr && va < surfs[i].addr + surfs[i].w * surfs[i].h * 4) return &surfs[i]; return 0; }
static void set_target(u32 c, u32 pitch, u32 z, u32 zpitch, u32 w, u32 h) { rsx_target(c, pitch, z, zpitch, w, h); rsx_cmd(NV40TCL_VIEWPORT_HORIZ, 2); rsx_word(w << 16); rsx_word(h << 16); }
static void clear(void) {
    u32 mask = 0; if (colour->clear) mask |= 0xF0; if (zeta->clear) mask |= 3; if (!mask) return;
    scissor(0, 0, colour->pw, colour->ph); state(NV40TCL_COLOR_MASK, 0x01010101); state(NV40TCL_DEPTH_WRITE_ENABLE, 1); state(STENCIL_MASK, 0xff);
    u32 v = colour->clear_value; if (colour->turned && v == 0x0000FFFF) v = 0xFF;      // the blue the sky covers: black until the sky is there
    u32 z = zeta->clear_value; rsx_reg(NV40TCL_CLEAR_VALUE_COLOR, v >> 8 | v << 24); rsx_reg(NV40TCL_CLEAR_VALUE_DEPTH, z << 8 | z >> 24); rsx_reg(NV40TCL_CLEAR_BUFFERS, mask); colour->clear = zeta->clear = 0;
}
static int bind_target(void) {
    u32 dim = R[0x11E], w = dim & 0x7ff, h = (dim >> 12 & 0x3ff) + 1, c = pa_to_va(R[0x11D] << 3), z = pa_to_va(R[0x11C] << 3); if (!w || (!c && !z)) return 0;
    if (!z || z == c) z = 1; if (!c) c = 2;              // one that is not there still gets a place of its own
    if (!colour || !zeta || colour->addr != c || zeta->addr != z || colour->w != w || colour->h != h || !target_set) {
        int n = nsurfs; Surf *a = surface(c, w, h, 0); int ai = a - surfs; zeta = surface(z, w, h, 1); colour = &surfs[ai]; if (nsurfs < n) { colour = surface(c, w, h, 0); zeta = surface(z, w, h, 1); }
        rsx_reg(NV40TCL_WAIT_FOR_IDLE, 0); set_target(colour->offset, colour->pitch, zeta->offset, zeta->pitch, colour->pw, colour->ph); target_set = 1;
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
            rsx_reg(NV40TCL_WAIT_FOR_IDLE, 0); rsx_reg(NV40TCL_TEX_CACHE_CTL, 1); set_texture(u, s->offset, ARGB_ROWS, 1, s->pw, s->ph, s->pitch, 3 | 3 << 8 | 3 << 16, ON, mag << 24 | mag << 16 | CONV); continue;
        }
        if (!w || !h || !va || fmt > 13 || w & (w - 1) || h & (h - 1) || va < VA_LINEAR || va >= VA_VRAM_END) { state(NV40TCL_TEX_ENABLE(u), 0); if (new_one(9, va, w, h, fmt)) k_log("a texture that is not one: %08x %u x %u format %u", va, w, h, fmt); continue; }
        while (levels > 1 && ((w >> (levels - 1)) < 8 || (h >> (levels - 1)) < 8)) levels--;
        Tex *t = find_tex(va, fmt, w, h, levels); if (!t) { state(NV40TCL_TEX_ENABLE(u), 0); continue; }
        u32 min = lin ? 2 : 1, bias = 0, most = 0, least = 0;
        if (levels > 1) { min = par >> 24 & 1 ? (lin ? 6 : 5) : (lin ? 4 : 3); most = (levels - 1) << 8; least = lod >> 24 & 15; if (least >= levels) least = levels - 1; least <<= 8; bias = (lod & 0x1fff); }
        set_texture(u, t->offset, ARGB, levels, w, h, 0, wrap, ON | least << 19 | most << 7, mag << 24 | min << 16 | CONV | bias);
    }
}
static void bind_tables(const FpKey *k) {
    static u32 rows[32 * 256] __attribute__((aligned(16))), offset, turn, fog = ~0u; static int first = 1; int change = first;
    if (k->light) { u32 d = first ? 0xffffff : pica.light_dirty & 0xffffff; first = 0; pica.light_dirty = 0; for (int l = 0; l < 24; l++) if (d >> l & 1) { fp_table(rows + l * 256, pica.light[l]); change = 1; } }
    if (fog != pica.fog_version) { fog = pica.fog_version; fp_fog(rows + 24 * 256, pica.fog); change = 1; }
    if (change || turn != rsx_turn) { memcpy(rsx_ring(25 * 1024, &offset), rows, 25 * 1024); turn = rsx_turn; rsx_reg(NV40TCL_TEX_CACHE_CTL, 1); }
    set_texture(3, offset, ARGB_ROWS, 1, 256, 32, 1024, 3 | 3 << 8 | 3 << 16, ON, 1 << 24 | 1 << 16 | CONV);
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
            if (!at[l]) { u32 n = (count - 1) * st + buffers[l].span; memcpy(rsx_ring(n + 16, &at[l]), P(va), n); }
            if (q->type == 3) array(s, 1, at[l] + q->at, st, q->n, 2); else array(s, 1, at[l] + (q->at & ~3u), st, q->type == 2 && (q->at >> 1 & 1) + q->n <= 2 ? 2 : 4, q->type == 2 ? 5 : 7);
            continue;
        }
        u32 to; float *f = rsx_ring(count * 16, &to); slow += count; va += q->at;
        for (u32 i = 0; i < count; i++, va += st, f += 4) { float v[4] = { 0, 0, 0, 1 }; for (int c = 0; c < q->n; c++) v[c] = q->type == 0 ? (float)(int8_t)rd8(va + c) : q->type == 1 ? (float)rd8(va + c) : q->type == 2 ? (float)(s16)rd16(va + 2 * c) : rdf(va + 4 * c); memcpy(f, v, 16); }
        array(s, 1, to, 16, 4, 2);
    }
}

static const u16 compare[8] = { 0x200, 0x207, 0x202, 0x205, 0x201, 0x203, 0x204, 0x206 };
static void draw_state(void) {
    int turned = colour->turned; float vw = pica_f24(R[0x41]) * SCALE, vh = pica_f24(R[0x43]) * SCALE; int vx = R[0x68] & 0x3ff, vy = R[0x68] >> 16 & 0x3ff; if (vx & 0x200) vx -= 0x400; if (vy & 0x200) vy -= 0x400;
    // depth: z / w goes from 0, near, to -1; with the 3DS's depth in w only its order counts, and its offset moves w a little
    float zs = pica_f24(R[0x4D]), zo = pica_f24(R[0x4E]), ds = zs, dof = zo; if (!(R[0x6D] & 1)) { ds = zs <= 0 ? -1 : 1; dof = zs <= 0 ? 0 : 1; if (zs < 0 && zo) { float k = zo / -zs, m = 1 / (1 + k); ds = -m; dof = 1 - m; } }
    float v[8]; v[3] = v[7] = 0; v[6] = ds * .5f; v[2] = dof - ds * .5f;      // the program hands over z as 2 * z / w + 1
    if (turned) { v[0] = (float)(((int)colour->h - vy) * SCALE) - vh; v[4] = -vh; v[1] = (float)(((int)colour->w - vx) * SCALE) - vw; v[5] = -vw; }
    else { v[0] = vx * SCALE + vw; v[4] = vw; v[1] = vy * SCALE + vh; v[5] = vh; }
    viewport(v);
    int x0 = 0, y0 = 0, x1 = colour->w, y1 = colour->h;
    if (R[0x65] & 3) { int a = R[0x66] & 0x3ff, b = R[0x66] >> 16 & 0x3ff, c = (R[0x67] & 0x3ff) + 1, d = (R[0x67] >> 16 & 0x3ff) + 1; if (a > x0) x0 = a; if (b > y0) y0 = b; if (c < x1) x1 = c; if (d < y1) y1 = d; }
    if (x1 < x0) x1 = x0; if (y1 < y0) y1 = y0;
    if (turned) scissor((colour->h - y1) * SCALE, (colour->w - x1) * SCALE, (y1 - y0) * SCALE, (x1 - x0) * SCALE); else scissor(x0 * SCALE, y0 * SCALE, (x1 - x0) * SCALE, (y1 - y0) * SCALE);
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
    static const u16 lo[16] = { 0x1500, 0x1501, 0x1502, 0x1503, 0x150F, 0x150C, 0x1505, 0x150A, 0x150E, 0x1507, 0x1508, 0x1506, 0x1509, 0x1504, 0x150B, 0x150D };
    u32 l = R[0x102] & 15; if (!blend && l == 6) { l = 3; state(NV40TCL_COLOR_MASK, 0); }      // the colour stays as it is: shadow volumes
    int logic = !blend && l != 3; state(NV40TCL_COLOR_LOGIC_OP_ENABLE, logic); if (logic) state(NV40TCL_COLOR_LOGIC_OP, lo[l]);
    state(NV40TCL_DEPTH_CONTROL, 1);
}
static void draw(int kind) {
    u32 count = kind == 2 ? pica.imm_n : R[0x228]; if (!ready || !count) return;
    draws++; rsx_room(); if (!bind_target()) { dropped++; return; }
    VpIn in[16]; if (kind == 2) { memset(in, 0, sizeof in); memset(attr, 0, sizeof attr); nattr = 0; } else read_layout(in);
    Fp *f = find_fp(); const FpKey *key = &fps[last_fp].k; Vp *v = find_vp(in, f->vary); if (f->bad || v->bad) { dropped++; return; }
    // the vertices it reads
    u32 first = R[0x22A], n = count, ix = R[0x227], iva = 0; int wide = ix >> 31;
    if (kind == 1) {
        iva = pa_to_va(((R[0x200] & 0x1fffffff) << 3) + (ix & 0x7fffffff)); u32 lo = ~0u, hi = 0;
        for (u32 i = 0; i < count; i++) { u32 q = wide ? rd16(iva + 2 * i) : rd8(iva + i); if (q < lo) lo = q; if (q > hi) hi = q; }
        first = lo; n = hi - lo + 1;
    }
    u32 bytes = f->words * 4 + 25 * 1024 + count * 2 + 4096; if (kind == 2) bytes += count * 192; else for (int l = 0; l < 12; l++) bytes += n * buffers[l].stride + 256;
    for (int a = 0; a < nattr; a++) if (attr[a].kind == 2) bytes += n * 16 + 128;
    rsx_reserve(bytes); bind_textures(key->tex); if (key->light || (key->buffer & 7) == 5) bind_tables(key); else state(NV40TCL_TEX_ENABLE(3), 0);
    static float num[FPN_COUNT][4]; fp_numbers(num, R); use_fp(f, num); use_vp(v); draw_state(); constants(0, pica.cf, 96);
    static const float upright[6][4] = { { 0, 1, .5f, -1 }, { 0, 1, 0, 0 }, { 1, 0, 0, 0 }, { 0, 0, 2, 1 }, { 0, 0, 0, 1 }, { 128, -256, 0, 0 } }, plain[2][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 } };
    constants(VPC_K, upright, 6); if (!colour->turned) constants(VPC_FIX, plain, 2);
    u32 used = v->inputs, have = 0;
    if (kind == 2) {
        u32 at; u64 perm = R[0x2BB] | (u64)R[0x2BC] << 32; int m = (R[0x242] & 15) + 1; if (m > 12) m = 12; memcpy(rsx_ring(count * 192, &at), pica_imm, count * 192);
        for (int a = 0; a < m; a++) { int s = perm >> 4 * a & 15; if (used >> s & 1) { array(s, 1, at + 16 * a, 192, 4, 2); have |= 1u << s; } }
    } else { send_vertices(first, n, used); for (int a = 0; a < nattr; a++) have |= 1u << attr[a].reg; }
    static const float none[4] = { 0, 0, 0, 1 }; for (int s = 0; s < 16; s++) if (!(used >> s & 1)) array(s, 0, 0, 0, 0, 0); else if (!(have >> s & 1)) constant_attribute(s, none);
    state(0x1738, 0); rsx_reg(NV40TCL_VTX_CACHE_INVALIDATE, 0);
    static const u8 prim[4] = { 5, 6, 7, 5 }; u32 mode = prim[R[0x25E] >> 8 & 3];
    if (kind == 1) {
        u32 at; u16 *to = rsx_ring(count * 2, &at); for (u32 i = 0; i < count; i++) to[i] = (wide ? rd16(iva + 2 * i) : rd8(iva + i)) - first;
        rsx_cmd(NV40TCL_VB_INDEX_BATCH_OFFSET, 2); rsx_word(at); rsx_word(1 << 4);
    }
    rsx_reg(NV40TCL_BEGIN_END, mode); u32 reg = kind == 1 ? NV40TCL_VB_INDEX_BATCH_DRAW : NV40TCL_VB_VERTEX_BATCH;
    for (u32 at = 0; at < count;) { u32 m = (count - at + 255) / 256; if (m > 1000) m = 1000; rsx_word(0x40000000 | m << 18 | reg); while (m--) { u32 q = count - at < 256 ? count - at : 256; rsx_word((q - 1) << 24 | at); at += q; } }
    rsx_reg(NV40TCL_BEGIN_END, 0);
}
void pica_draw(int indexed) { draw(indexed); }
void pica_draw_imm(void) { draw(2); }
const uint32_t *pica_jump(uint32_t pa, uint32_t bytes) { u32 va = pa_to_va(pa); if (!va) return 0; cap_jump(va, bytes); return P(va); }
void gpu_list(const u32 *w, u32 va, u32 bytes) { lists++; pica_list(w, va, bytes); if (ready) rsx_submit(); }

// ---- copies
static void quad(const Surf *s, float sx, float sy, float sw, float sh, int smooth, int x, int y, int w, int h, int tw, int th) {   // part of a surface over part of the target
    rsx_room(); rsx_reserve(8192); rsx_reg(NV40TCL_WAIT_FOR_IDLE, 0); rsx_reg(NV40TCL_TEX_CACHE_CTL, 1);
    state(NV40TCL_DEPTH_TEST_ENABLE, 0); state(NV40TCL_DEPTH_WRITE_ENABLE, 0); state(STENCIL_ON, 0); state(NV40TCL_BLEND_ENABLE, 0); state(NV40TCL_COLOR_LOGIC_OP_ENABLE, 0); state(NV40TCL_CULL_FACE_ENABLE, 0); state(NV40TCL_COLOR_MASK, 0x01010101); state(NV40TCL_DEPTH_CONTROL, 1 << 4);
    scissor(x, y, w, h); float v[8] = { tw * .5f, th * .5f, .5f, 0, tw * .5f, th * .5f, .5f, 0 }; viewport(v);
    set_texture(0, s->offset, ARGB_ROWS, 1, s->pw, s->ph, s->pitch, 3 | 3 << 8 | 3 << 16, ON, (smooth ? 2 << 24 | 2 << 16 : 1 << 24 | 1 << 16) | CONV); for (int u = 1; u < 4; u++) state(NV40TCL_TEX_ENABLE(u), 0);
    use_vp(&copy_vp); use_fp(&copy_fp, 0); u32 at; float *q = rsx_ring(64, &at), c[16];
    for (int i = 0; i < 4; i++) { float a = i == 1 || i == 2, b = i >= 2; c[4 * i] = (x + a * w) * 2 / tw - 1; c[4 * i + 1] = (y + b * h) * 2 / th - 1; c[4 * i + 2] = (sx + a * sw) / s->pw; c[4 * i + 3] = (sy + b * sh) / s->ph; }
    memcpy(q, c, 64); for (int i = 0; i < 16; i++) array(i, i == 0 || i == 8, at + (i ? 8 : 0), 16, 2, 2);
    state(0x1738, 0); rsx_reg(NV40TCL_VTX_CACHE_INVALIDATE, 0); rsx_reg(NV40TCL_BEGIN_END, 8); rsx_reg(NV40TCL_VB_VERTEX_BATCH, 3u << 24); rsx_reg(NV40TCL_BEGIN_END, 0);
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
void gpu_transfer(u32 in, u32 out, u32 id, u32 od, u32 flags) {
    if (new_one(in, out, id, od, flags)) k_log("transfer %08x (%ux%u) -> %08x (%ux%u) %08x", in, id & 0xffff, id >> 16, out, od & 0xffff, od >> 16, flags);
    Surf *s = inside(in); u32 w = od & 0xffff, h = od >> 16; if (!ready || !s || !w || !h) return;
    int across = flags >> 24 & 3 ? 2 : 1, down = (flags >> 24 & 3) == 2 ? 2 : 1; w /= across; h /= down;
    if (s->clear) { Surf *c = colour, *z = zeta; Surf none = { 0 }; colour = s; zeta = &none; rsx_room(); set_target(s->offset, s->pitch, s->offset, s->pitch, s->pw, s->ph); clear(); colour = c; zeta = z; }
    Surf *p = 0; for (int i = 0; i < npics; i++) if (pics[i].addr == out) p = &pics[i];
    if (p && (p->w != w || p->h != h || p->turned != s->turned)) { retire(p->mem); make(p, out, w, h, s->turned, 0); }
    if (!p) { if (npics == 16) { rsx_finish(); for (int i = 0; i < npics; i++) rsx_free(pics[i].mem); npics = 0; } p = &pics[npics++]; make(p, out, w, h, s->turned, 0); }
    u32 row = (in - s->addr) / (s->w * 4); rsx_room(); set_target(p->offset, p->pitch, p->offset, p->pitch, p->pw, p->ph); target_set = 0;
    if (s->turned) quad(s, row * SCALE, 0, h * down * SCALE, w * across * SCALE, across > 1, 0, 0, p->pw, p->ph, p->pw, p->ph); else quad(s, 0, row * SCALE, w * across * SCALE, h * down * SCALE, across > 1, 0, 0, p->pw, p->ph, p->pw, p->ph);
}
// What never changes. Showing a frame puts the RSX's registers back to the system's defaults, so nothing sent before it
// counts any more (programs and their numbers stay).
static void fixed_state(void) {
    rsx_room(); memset(known, 0, sizeof known); target_set = 0;
    state(NV40TCL_TRANSFORM_TIMEOUT, 0x0020FFFF); for (int i = 0; i < 10; i++) state(NV40TCL_TEX_COORD_CONTROL(i), 0);
    for (int i = 0; i < 8; i++) { rsx_cmd(NV40TCL_VIEWPORT_CLIP_HORIZ(i), 2); rsx_word(4095u << 16); rsx_word(4095u << 16); }
    rsx_cmd(NV40TCL_DEPTH_RANGE, 2); rsx_word(fbits(0)); rsx_word(fbits(1)); state(NV40TCL_SHADE_MODEL, 0x1D01); state(NV40TCL_MRT_COLOR_MASK, 0); state(NV40TCL_ALPHA_TEST_ENABLE, 0); state(STENCIL_TWO_SIDED, 0); state(STENCIL_ON, 0);
    state(NV40TCL_DITHER_ENABLE, 0); state(NV40TCL_TWO_SIDE_LIGHT_EN, 0); state(NV40TCL_POLYGON_OFFSET_FILL_ENABLE, 0); state(NV40TCL_CLIP_PLANE_ENABLE, 0); state(NV40TCL_FRONT_FACE, 0x900);
    for (int i = 0; i < 16; i++) state(NV40TCL_VTXFMT(i), 2);
}
static u32 last_top, last_bottom;
void gpu_show(u32 top, u32 bottom) {
    if (!ready) return;
    const Surf *a = 0, *b = 0; for (int i = 0; i < npics; i++) { if (pics[i].addr == top) a = &pics[i]; if (pics[i].addr == bottom) b = &pics[i]; }
    last_top = top; last_bottom = bottom; rsx_room(); u32 W = rsx_w, H = rsx_h; set_target(rsx_back(), W * 4, rsx_back(), W * 4, W, H); target_set = 0;
    scissor(0, 0, W, H); state(NV40TCL_COLOR_MASK, 0x01010101); rsx_reg(NV40TCL_CLEAR_VALUE_COLOR, 0); rsx_reg(NV40TCL_CLEAR_BUFFERS, 0xF0);
    // both side by side: the upper one 7 parts of 10 of the width, the lower one the rest
    int tw = W * 7 / 10, th = tw * 240 / 400, bw = W - tw, bh = bw * 240 / 320; if (th > (int)H) { th = H; tw = th * 400 / 240; }
    if (a) quad(a, 0, 0, a->pw, a->ph, 1, 0, (H - th) / 2, tw, th, W, H);
    if (b) quad(b, 0, 0, b->pw, b->ph, 1, tw, (H + th) / 2 - bh, bw, bh, W, H);
    rsx_show(); fixed_state(); shows++; free_old();
}
void gpu_status(void) { k_log("drawing: %u lists, %u draws, %u left out, %u shown (%08x %08x), %u textures of %u KB, %u decoded, %u vertices the slow way, %d + %d programs", lists, draws, dropped, shows, last_top, last_bottom, textures, texture_bytes >> 10, decodes, slow, nvps, nfps); }
void gpu_init(void) {
    if (!rsx_open()) { k_log("the RSX did not open"); return; }
    vp_copy(&building_vp); take_vp(&copy_vp, &building_vp); fp_copy(&building_fp); take_fp(&copy_fp, &building_fp);
    fixed_state(); ready = 1;
}
void gpu_copy(u32 in, u32 out, u32 size, u32 ig, u32 og) {
    if (new_one(in, out, size, ig, og)) k_log("copy %08x -> %08x %x bytes %08x %08x", in, out, size, ig, og);
    u32 iw = (ig & 0xffff) * 16, is = (ig >> 16) * 16, ow = (og & 0xffff) * 16, os = (og >> 16) * 16;
    if (!iw || !ow) { g_copy(out, in, size); return; }
    for (u32 ir = iw, orr = ow; size;) { u32 n = ir < orr ? ir : orr; if (n > size) n = size; g_copy(out, in, n); size -= n; in += n; out += n; ir -= n; orr -= n; if (!ir) { in += is; ir = iw; } if (!orr) { out += os; orr = ow; } }
}
