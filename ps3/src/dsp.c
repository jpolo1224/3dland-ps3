// The 3DS's sound chip, as its library sees it: 24 voices described in shared memory, mixed 160 samples at a time.
// After 3DNewLand's native/runtime/dsp.c (GPL-3.0-or-later); the layout of the shared memory is Azahar's.
// The PS3's audio output is the clock: whenever it needs more, the chip runs for another 160 samples.
#include "g3.h"
#include "settings.h"
#include <audio/audio.h>
#include <malloc.h>
#include <ppu-lv2.h>
#include <lv2/mutex.h>
#include <sys/event_queue.h>
#include <sysmodule/sysmodule.h>
#define REGION(i) (0x1FF50000u + 0x20000u * (i))
#define VOICES 24
#define QUEUE 16
static sys_lwmutex_t D; static KObject *pipe_event, *sem_event; static int running, have; static u8 answer[64]; static u32 answer_len;
static u32 ticks, short_of;

typedef struct { u32 len, pos, at; u16 id; u8 loop, queued, played, fmt, stereo, history; s16 y[2]; } Buf;
typedef struct {
    int enabled, changed, playing, starved; u16 sync, id, last; float rate, gain[3][4], from[3][4]; u8 ramp[3], fmt, stereo;
    Buf q[QUEUE]; int nq; Buf cur; u32 pos, frac;         // where it is, in samples and 65536ths
    int at, a[2], b[2], block, next, y1, y2, s1, s2; s16 pcm[14], coef[16];
} Voice;
static Voice voices[VOICES]; static float master[3] = { 1.f, 0, 0 }; static int aux[2];
static float mix[3][4][160] __attribute__((aligned(16)));

static u32 dsp32(u32 a) { u32 v = rd32(a); return v << 16 | v >> 16; }
static int clamp(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static void push(Voice *s, Buf b) { if (s->nq == QUEUE) return; int i = s->nq++; while (i > 0 && s->q[i - 1].id > b.id) { s->q[i] = s->q[i - 1]; i--; } s->q[i] = b; }
static void fetch(Voice *s, int i, int *o) {
    const Buf *b = &s->cur; if (!b->at || i < 0 || (u32)i >= b->len) { o[0] = o[1] = 0; return; }
    if (b->fmt == 2) {
        int k = i / 14; if (k < s->block) { s->next = 0; s->y1 = s->s1; s->y2 = s->s2; s->block = -1; }
        while (s->next <= k) {
            u32 a = b->at + 8 * s->next, h = rd8(a); int sc = 1 << (h & 15), c1 = s->coef[2 * (h >> 4 & 7)], c2 = s->coef[2 * (h >> 4 & 7) + 1];
            for (int n = 0; n < 14; n++) { u32 y = rd8(a + 1 + n / 2); int v = n & 1 ? y & 15 : y >> 4; if (v >= 8) v -= 16; v = clamp((sc * v * 2048 + 1024 + c1 * s->y1 + c2 * s->y2) >> 11); s->pcm[n] = (s16)v; s->y2 = s->y1; s->y1 = v; }
            s->block = s->next++;
        }
        o[0] = o[1] = s->pcm[i % 14]; return;
    }
    int ch = b->stereo == 2 ? 2 : 1;
    for (int c = 0; c < 2; c++) { u32 n = (u32)i * ch + (ch == 2 ? c : 0); o[c] = b->fmt == 1 ? (s16)rd16(b->at + 2 * n) : (int8_t)rd8(b->at + n) * 256; }
}
static int start(Voice *s, int on) {               // the next buffer of its queue
    if (!s->nq) return 0;
    Buf b = s->q[0]; memmove(s->q, s->q + 1, (size_t)--s->nq * sizeof b);
    s->cur = b; s->playing = 1; s->id = b.id; s->last = 0; s->pos = b.played ? 0 : b.pos; if (!on) s->frac = 0; s->changed = b.queued && !b.played;
    if (b.loop) { b.played = 1; push(s, b); }
    if (s->cur.history) { s->y1 = s->cur.y[0]; s->y2 = s->cur.y[1]; }
    s->s1 = s->y1; s->s2 = s->y2; s->block = -1; s->next = 0;
    int p0 = s->a[0], p1 = s->a[1]; s->at = (int)s->pos; fetch(s, s->at, s->a); s->b[0] = on ? p0 : s->a[0]; s->b[1] = on ? p1 : s->a[1]; return 1;
}
static void voice_set(Voice *s, u32 c, u32 coef) {
    u32 d = rd32(c); if (!d) return;
    if (d & 1u << 29) { memset(s, 0, sizeof *s); s->rate = 1.f; s->stereo = 1; }
    if (d & 1u << 4) s->nq = 0;
    if (d & 1u << 16) s->enabled = rd8(c + 0xA0) != 0;
    if (d & 1u << 28) s->sync = (u16)rd16(c + 0xA2);
    if (d & 1u << 2) for (int k = 0; k < 16; k++) s->coef[k] = (s16)rd16(coef + 2 * k);
    if (d & 1u << 18) { float r = rdf(c + 0x34); s->rate = r > 0 ? r : 1.f; }
    for (int m = 0; m < 3; m++) if (d & 1u << (25 + m)) { if (!s->ramp[m]) memcpy(s->from[m], s->gain[m], 16); for (int k = 0; k < 4; k++) s->gain[m][k] = rdf(c + 4 + 16 * m + 4 * k); s->ramp[m] = 1; }
    if (d & (1u << 30 | 3)) { u32 f = rd16(c + 0xB4); s->stereo = f & 3; s->fmt = f >> 2 & 3; }
    u32 pos = d & 1u << 21 ? dsp32(c + 0xA4) : 0;
    if (d & 1u << 30) { u32 n = dsp32(c + 0xB0), f = rd16(c + 0xBC); if ((s32)n >= 0) push(s, (Buf){ n, pos, pa_to_va(dsp32(c + 0xAC)), (u16)rd16(c + 0xBE), f >> 1 & 1, 0, 0, s->fmt, s->stereo, f & 1, { (s16)rd16(c + 0xB8), (s16)rd16(c + 0xBA) } }); }
    if (d & 1u << 19) {
        u32 which = rd16(c + 0x4A);
        for (int i = 0; i < 4; i++) if (which >> i & 1) { u32 o = c + 0x4C + 20 * i, n = dsp32(o + 4); if ((s32)n >= 0) push(s, (Buf){ n, 0, pa_to_va(dsp32(o)), (u16)rd16(o + 0x10), rd8(o + 0xF) != 0, 1, 0, s->fmt, s->stereo, (u8)rd8(o + 0xE), { (s16)rd16(o + 0xA), (s16)rd16(o + 0xC) } }); }
        wr16(c + 0x4A, 0);
    }
    wr32(c, 0);
}
static void voice(Voice *s) {
    if (!s->playing) { if (start(s, 0)) s->starved = 0; else { if (s->starved++ < 40) return; s->enabled = 0; s->changed = 1; s->last = s->id; s->id = 0; return; } }
    static float l[160], r[160]; int n = 0; u32 step = (u32)(s->rate * 65536.f + .5f);
    for (; n < 160; n++) {
        for (int g = 0; s->pos >= s->cur.len && g < 8; g++) { s->playing = 0; if (!start(s, 1)) break; }
        if (!s->playing || s->pos >= s->cur.len) break;
        while (s->at < (int)s->pos) { s->b[0] = s->a[0]; s->b[1] = s->a[1]; fetch(s, ++s->at, s->a); }
        l[n] = (float)(s->b[0] * 65536 + (int)(((s64)(s->a[0] - s->b[0])) * s->frac)) * (1.f / 65536.f); r[n] = (float)(s->b[1] * 65536 + (int)(((s64)(s->a[1] - s->b[1])) * s->frac)) * (1.f / 65536.f);
        u32 f = s->frac + step; s->pos += f >> 16; s->frac = f & 0xffff;
    }
    for (int m = 0; m < 3; m++) for (int c = 0; c < 4; c++) {
        float g = s->gain[m][c], v = s->ramp[m] ? s->from[m][c] : g, k = (g - v) * (1.f / 159.f); if (v == 0.f && k == 0.f) continue;
        const float *in = c & 1 ? r : l; float *o = mix[m][c]; for (int i = 0; i < n; i++) { o[i] += in[i] * v; v += k; }
    }
    for (int m = 0; m < 3; m++) if (s->ramp[m]) { s->ramp[m] = 0; memcpy(s->from[m], s->gain[m], 16); }
    if (s->playing && s->pos >= s->cur.len) { s->playing = 0; start(s, 1); }
}
static void tick(float out[160][2]) {
    memset(mix, 0, sizeof mix); int tell = !pipe_event || !pipe_event->signaled;
    u32 c0 = rd16(REGION(0) + 0x7FFE), c1 = rd16(REGION(1) + 0x7FFE); int cur = c0 == 0xFFFF && c1 != 0xFFFE ? 1 : c1 == 0xFFFF && c0 != 0xFFFE ? 0 : c0 > c1 ? 0 : 1;
    u32 in = REGION(cur), to = REGION(!cur), dc = in + 0x2860, d = rd32(dc);
    if (d & 1u << 16) master[0] = rdf(dc + 4); if (d & 1u << 24) master[1] = rdf(dc + 8); if (d & 1u << 25) master[2] = rdf(dc + 12);
    if (d & 1u << 8) aux[0] = rd16(dc + 0x28) != 0; if (d & 1u << 9) aux[1] = rd16(dc + 0x2A) != 0; wr32(dc, 0);
    for (int i = 0; i < VOICES; i++) {
        Voice *s = &voices[i]; if (!s->rate) s->rate = 1.f;
        voice_set(s, in + 0x3D24 + 192 * i, in + 0x4F24 + 32 * i);
        if (s->enabled) voice(s); else for (int m = 0; m < 3; m++) { s->ramp[m] = 0; memcpy(s->from[m], s->gain[m], 16); }
        u32 st = to + 0x0D00 + 12 * i; wr32(st, (u32)s->sync << 16 | (u32)(s->changed != 0) << 8 | (s->enabled != 0)); if (tell) s->changed = 0;
        wr32(st + 4, s->pos << 16 | s->pos >> 16); wr32(st + 8, (u32)s->last << 16 | s->id);
    }
    for (int b = 0; b < 2; b++) if (aux[b]) {               // a mix the game works on itself comes back a round later
        u32 *send = P(to + 0x2924 + 0xA00 * b), *back = P(in + 0x2924 + 0xA00 * b);
        for (int c = 0; c < 4; c++) for (int k = 0; k < 160; k++) { send[160 * c + k] = (u32)(s32)mix[b + 1][c][k]; mix[b + 1][c][k] = (float)(s32)back[160 * c + k]; }
    }
    for (int c = 0; c < 2; c++) for (int k = 0; k < 160; k++) {
        float v = 0; for (int m = 0; m < 3; m++) v += master[m] * (mix[m][c][k] + mix[m][c + 2][k]);
        out[k][c] = (v > 32767.f ? 32767.f : v < -32768.f ? -32768.f : v) * (1.f / 32768.f);
    }
    ticks++; if (tell && pipe_event) k_signal(pipe_event);
}
static void output(void *p) {
    (void)p; static float src[162][2]; u32 at = 160 << 16; const u32 step = (u32)(32728.0 / 48000.0 * 65536.0 + .5);
    sysModuleLoad(SYSMODULE_AUDIO); audioPortParam a; audioPortConfig c; u32 port; sys_event_queue_t q; u64 key; sys_event_t e;
    a.numChannels = AUDIO_PORT_2CH; a.numBlocks = AUDIO_BLOCK_8; a.attrib = 0; a.level = 1.f;
    int bad = audioInit() || audioPortOpen(&a, &port) || audioGetPortConfig(port, &c) || audioCreateNotifyEventQueue(&q, &key) || audioSetNotifyEventQueue(key); sysEventQueueDrain(q);
    if (bad || audioPortStart(port)) k_fatal("no sound output");
    u32 wrote = (u32)*(volatile u64 *)P(c.readIndex);
    for (;;) {
        if (sysEventQueueReceive(q, &e, 1000000)) continue;
        u32 now = (u32)*(volatile u64 *)P(c.readIndex);
        for (int n = 0; n < 3 && ((wrote - now) & 7) < 3; n++) {  // three blocks ahead, 16 ms
            wrote = (wrote + 1) & 7; float *o = (float *)P(c.audioDataStart + wrote * 256 * 2 * 4);
            for (int i = 0; i < 256; i++) {
                if (at >= 160 << 16) { at -= 160 << 16; src[0][0] = src[160][0]; src[0][1] = src[160][1]; sysLwMutexLock(&D, 0); if (running && !k_paused) { tick(src + 1); float v = set[S_VOLUME] / 100.f; if (v < 1) for (int j = 1; j <= 160; j++) { src[j][0] *= v; src[j][1] *= v; } } else memset(src + 1, 0, 160 * 8); sysLwMutexUnlock(&D); }
                u32 k = at >> 16; float f = (float)(at & 0xffff) * (1.f / 65536.f); o[2 * i] = src[k][0] + (src[k + 1][0] - src[k][0]) * f; o[2 * i + 1] = src[k][1] + (src[k + 1][1] - src[k][1]) * f; at += step;
            }
        }
    }
}
void dsp_handle(struct KThread *t, u32 *cmd, KObject *s) {
    (void)s; u32 id = cmd[0] >> 16, a = cmd[1];
    if (!have) { sys_lwmutex_attr_t m; memset(&m, 0, sizeof m); m.attr_protocol = SYS_LWMUTEX_ATTR_PROTOCOL; m.attr_recursive = SYS_LWMUTEX_ATTR_RECURSIVE; m.name[0] = 'D'; sysLwMutexCreate(&D, &m); have = 1; k_host_thread(output, 0, 500, 0x8000, "sound"); }
    switch (id) {
    case 0x01: case 0x02: case 0x04: cmd[0] = HDR(id, 2, 0); cmd[1] = RES_OK; cmd[2] = 1; return;
    case 0x03: case 0x07: case 0x12: case 0x13: case 0x14: case 0x17: case 0x21: cmd[0] = HDR(id, 1, 0); cmd[1] = RES_OK; return;
    case 0x0C: cmd[0] = HDR(id, 2, 0); cmd[1] = RES_OK; cmd[2] = (a << 1) + 0x1FF40000u; return;
    case 0x0D:
        if (a == 2) {
            u32 to = rd8(cmd[4]); k_log("sound: state %u", to); sysLwMutexLock(&D, 0); running = to == 0 || to == 2;
            if (running) {
                static const u16 where[15] = { 0xBFFF, 0x9E92, 0x8680, 0xA792, 0x9430, 0x8400, 0x8540, 0x9492, 0x8710, 0x8410, 0xA912, 0xAA12, 0xAAD2, 0xAC52, 0xAC5C };
                answer[0] = 15; answer[1] = 0; for (int i = 0; i < 15; i++) { answer[2 + 2 * i] = (u8)where[i]; answer[3 + 2 * i] = (u8)(where[i] >> 8); }
                answer_len = 32;
            }
            sysLwMutexUnlock(&D); if (pipe_event) k_signal(pipe_event);
        }
        cmd[0] = HDR(id, 1, 0); cmd[1] = RES_OK; return;
    case 0x0E: case 0x10: { u32 n = cmd[3] & 0xffff, to = cmd[0x41]; if (a != 2) n = 0; if (n > answer_len) n = answer_len; if (to) g_put(to, answer, n); memmove(answer, answer + n, answer_len - n); answer_len -= n; cmd[0] = HDR(id, 2, 2); cmd[1] = RES_OK; cmd[2] = n; cmd[3] = n << 14 | 2; cmd[4] = to; return; }
    case 0x0F: cmd[0] = HDR(id, 2, 0); cmd[1] = RES_OK; cmd[2] = a == 2 ? answer_len : 0; return;
    case 0x11: cmd[0] = HDR(id, 2, 2); cmd[1] = RES_OK; cmd[2] = 1; cmd[3] = a << 4 | 0xA; return;
    case 0x15: if (a == 2 && cmd[2] == 2) pipe_event = k_keep(k_obj(t, cmd[4])); cmd[0] = HDR(id, 1, 0); cmd[1] = RES_OK; return;
    case 0x16: if (!sem_event) sem_event = k_keep(k_alloc(KO_EVENT)); cmd[0] = HDR(id, 1, 2); cmd[1] = RES_OK; cmd[2] = 0; cmd[3] = k_new_handle(sem_event); return;
    case 0x1F: cmd[0] = HDR(id, 2, 0); cmd[1] = RES_OK; cmd[2] = 0; return;
    default: k_log("dsp::DSP: request %08x is answered with nothing", cmd[0]); cmd[0] = HDR(id, 1, 0); cmd[1] = RES_OK;
    }
}
