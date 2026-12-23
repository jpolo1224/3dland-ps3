// The 3DS's services, as far as the game asks. After 3DNewLand's native/runtime/services.c (GPL-3.0-or-later).
// A request and its answer are words in the thread's command buffer.
#include "g3.h"

static void plain(u32 *cmd) { cmd[0] = HDR(cmd[0] >> 16, 1, 0); cmd[1] = RES_OK; }
static void unknown(const char *svc, u32 *cmd) {
    static u32 seen[96][2]; static int n; u32 k = (u32)(uintptr_t)svc; int i = 0;
    while (i < n && (seen[i][0] != cmd[0] || seen[i][1] != k)) i++;
    if (i == n && n < 96) { seen[n][0] = cmd[0]; seen[n++][1] = k; k_log("%s: request %08x is answered with nothing", svc, cmd[0]); }
    plain(cmd);
}
static void word_bytes(char *to, const u32 *w, int n) { for (int i = 0; i < n; i++) to[i] = (char)(w[i / 4] >> 8 * (i & 3)); }

static void srv_handle(struct KThread *t, u32 *cmd, KObject *s) {
    (void)t; (void)s;
    switch (cmd[0]) {
    case 0x00010002: plain(cmd); return;
    case 0x00020000: { KObject *o = k_alloc(KO_SEMAPHORE); o->max = 0x7fffffff; cmd[0] = HDR(2, 1, 2); cmd[1] = RES_OK; cmd[2] = 0x20; cmd[3] = k_new_handle(o); return; }
    case 0x00050100: {
        char n[12] = { 0 }; word_bytes(n, cmd + 1, 8); if (cmd[3] < 8) n[cmd[3]] = 0;
        u32 h = k_session(n); if (!h) k_log("no service \"%s\"", n);
        cmd[0] = HDR(5, 1, 2); cmd[1] = h ? RES_OK : 0xD8E06406u; cmd[2] = 0; cmd[3] = h; return;
    }
    case 0x000B0000: cmd[0] = HDR(0xB, 2, 0); cmd[1] = RES_OK; cmd[2] = 0; return;
    default: unknown("srv:", cmd);
    }
}
static void other_handle(struct KThread *t, u32 *cmd, KObject *s) { (void)t; unknown(s->svc->name, cmd); }

// ---- APT: the HOME Menu's side of a running program
static struct { u32 lock, notice, param, cmd, sender, size, handle; int pending; u8 data[0x100]; } apt;
// The Mii picker answers at once with the open-source standard Mii, called "Player"
static u32 mii_answer(u8 *o) {
    static const u8 head[0x1A] = { 3, 0, 0x10, 0x30, 0xD2, 0x85, 0xB6, 0xB3, 0, 0xC8, 0x85, 0x0A, 0x98, 0x39, 0x1E, 0xE4, 0x40, 0xF4, 7, 0xB7, 0x37, 0x10, 0, 0, 0xA6, 0 };
    static const u8 look[0x1A] = { 0x40, 0x40, 0, 0, 0x21, 1, 2, 0x68, 0x44, 0x18, 0x26, 0x34, 0x46, 0x14, 0x81, 0x12, 0x17, 0x68, 0x0D, 0, 0, 0x29, 0, 0x52, 0x48, 0x50 };
    memset(o, 0, 0x84); u8 *m = o + 0x0C; memcpy(m, head, sizeof head); memcpy(m + 0x2E, look, sizeof look);
    for (int i = 0; i < 6; i++) m[0x1A + 2 * i] = m[0x48 + 2 * i] = (u8)"Player"[i];
    u16 crc = 0; for (int i = 0; i < 0x5E; i++) { crc ^= (u16)(m[i] << 8); for (int b = 0; b < 8; b++) crc = (u16)(crc & 0x8000 ? crc << 1 ^ 0x1021 : crc << 1); }
    o[0x6A] = (u8)(crc >> 8); o[0x6B] = (u8)crc; memset(o + 8, 0xFF, 4); return 0x84;
}
static void apt_give(struct KThread *t, u32 cmd, u32 sender, u32 size, u32 handle) {
    apt.pending = 1; apt.cmd = cmd; apt.sender = sender; apt.size = size; apt.handle = handle;
    KObject *e = k_obj(t, apt.param); if (e) k_signal(e);
}
static void apt_handle(struct KThread *t, u32 *cmd, KObject *s) {
    (void)s; u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x01:
        if (!apt.lock) apt.lock = k_new_handle(k_alloc(KO_MUTEX));
        cmd[0] = HDR(1, 3, 2); cmd[1] = RES_OK; cmd[2] = cmd[3] = 0; cmd[4] = 0x04000000; cmd[5] = apt.lock; return;
    case 0x02: {
        KObject *p = k_alloc(KO_EVENT); apt.notice = k_new_handle(k_alloc(KO_EVENT)); apt.param = k_new_handle(p);
        apt.pending = 1; apt.cmd = 1; p->signaled = 1;      // the HOME Menu's "wake up"
        cmd[0] = HDR(2, 1, 3); cmd[1] = RES_OK; cmd[2] = 0x04000000; cmd[3] = apt.notice; cmd[4] = apt.param; return;
    }
    case 0x0D: case 0x0E: {
        u32 n = apt.pending ? apt.size : 0, want = cmd[2], tls = k_tls(t), to = rd32(tls + 0x184), room = rd32(tls + 0x180) >> 14;
        if (n > want) n = want; if (n > room) n = room;
        if (n && to) g_put(to, apt.data, n);
        cmd[0] = HDR(id, 4, 4); cmd[1] = RES_OK; cmd[2] = apt.pending ? apt.sender : 0; cmd[3] = apt.pending ? apt.cmd : 0; cmd[4] = n;
        cmd[5] = 0x10; cmd[6] = apt.pending ? apt.handle : 0; cmd[7] = n << 14 | 2; cmd[8] = to;
        if (id == 0x0D) { apt.pending = 0; apt.size = apt.sender = apt.handle = 0; }
        return;
    }
    case 0x06: { u32 a = cmd[1]; int lib = a >= 0x401 && a <= 0x409; cmd[0] = HDR(6, 7, 0); cmd[1] = RES_OK; cmd[2] = lib ? 0x8000u | (a & 0xff) << 8 : 0; cmd[3] = lib ? 0x00040030u : 0; cmd[4] = 0; cmd[5] = cmd[6] = lib; cmd[7] = 0; return; }
    case 0x09: { u32 a = cmd[1]; cmd[0] = HDR(9, 2, 0); cmd[1] = RES_OK; cmd[2] = a == 0x300 || (a >= 0x401 && a <= 0x409); return; }
    case 0x0B: case 0x4B: cmd[0] = HDR(id, 2, 0); cmd[1] = RES_OK; cmd[2] = 0; return;
    case 0x0C: {
        u32 dst = cmd[2], sig = cmd[3], need = cmd[4] >= 4 && cmd[8] ? rd32(cmd[8]) : 0; plain(cmd);   // the block has to hold the copy of the screens
        if (dst >= 0x401 && dst <= 0x409 && sig == 2) { static u32 mem; if (!mem) { KObject *m = k_alloc(KO_SHMEM); m->size = need > 0x8000 && need <= 0xF0000 ? need : 0x8000; k_log("applet %x: a block of %x bytes (%x asked)", dst, m->size, need); mem = k_new_handle(m); } apt_give(t, 3, dst, 0, mem); }
        return;
    }
    case 0x1E: { u32 a = cmd[1]; plain(cmd); k_log("applet %x: opened and closed", a); apt_give(t, 0xA, a, a == 0x402 ? mii_answer(apt.data) : 0, 0); return; }
    case 0x03: case 0x16: case 0x18: case 0x43: case 0x3E: case 0x3F: plain(cmd); return;
    default: unknown("APT:U", cmd);
    }
}

// ---- cfg: the console's settings
static void cfg_handle(struct KThread *t, u32 *cmd, KObject *s) {
    (void)t; (void)s; u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x01: {
        u32 size = cmd[1], blk = cmd[2], to = cmd[4]; u8 b[256]; memset(b, 0, sizeof b); if (size > sizeof b) k_fatal("setting %08x has %u bytes", blk, size);
        for (u32 i = 0; i < size; i++) wr8(to + i, 0);
        switch (blk) {
        case 0x00050005: { static const float f[8] = { 62.f, 289.f, 76.80000305f, 46.08000183f, 10.f, 5.f, 55.58000183f, 21.56999969f }; for (u32 i = 0; i < 8 && 4 * i < size; i++) { u32 u; memcpy(&u, f + i, 4); wr32(to + 4 * i, u); } break; }
        case 0x000A0002: wr8(to, 1); break;                  // English
        case 0x000B0000: if (size >= 4) wr8(to + 3, 49); break;   // the United States
        case 0x000A0000: for (u32 i = 0; i < 6 && 2 * i + 1 < size; i++) wr8(to + 2 * i, "Player"[i]); break;
        case 0x000A0001: if (size >= 2) { wr8(to, 1); wr8(to + 1, 1); } break;
        case 0x00070001: wr8(to, 1); break;                  // stereo
        case 0x000F0004: case 0x00130000: break;
        default: k_log("setting %08x (%u bytes) is not known: zeros", blk, size);
        }
        cmd[0] = HDR(1, 1, 2); cmd[1] = RES_OK; cmd[2] = size << 4 | 0xC; cmd[3] = to; return;
    }
    case 0x02: cmd[0] = HDR(2, 2, 0); cmd[1] = RES_OK; cmd[2] = 1; return;
    case 0x03: cmd[0] = HDR(3, 3, 0); cmd[1] = RES_OK; cmd[2] = 0x12345678; cmd[3] = 0xdef0; return;
    case 0x04: cmd[0] = HDR(4, 2, 0); cmd[1] = RES_OK; cmd[2] = 1; return;
    case 0x05: cmd[0] = HDR(5, 2, 0); cmd[1] = RES_OK; cmd[2] = 0; return;
    case 0x06: cmd[0] = HDR(6, 2, 0); cmd[1] = RES_OK; cmd[2] = 1; return;
    default: unknown("cfg:u", cmd);
    }
}
static void err_handle(struct KThread *t, u32 *cmd, KObject *s) {
    (void)t; (void)s; for (int i = 0; i < 16; i += 4) k_log("err:f %08x %08x %08x %08x", cmd[i], cmd[i + 1], cmd[i + 2], cmd[i + 3]);
    k_fatal("the game reports an error it can't go on from: %08x", cmd[2]);
}

// ---- hid: the buttons live in shared memory (input.c)
static void hid_handle(struct KThread *t, u32 *cmd, KObject *s) {
    (void)t; (void)s; static u32 h[6]; static KObject *e1; u32 id = cmd[0] >> 16;
    if (id == 0x0A) {
        if (!h[0]) {
            KObject *m = k_alloc(KO_SHMEM); m->size = 0x2B0; h[0] = k_new_handle(m);
            for (int i = 1; i < 6; i++) { KObject *e = k_alloc(KO_EVENT); h[i] = k_new_handle(e); if (i == 1) e1 = e; }
            input_bind(k_keep(m), k_keep(e1));
        }
        cmd[0] = HDR(0xA, 1, 7); cmd[1] = RES_OK; cmd[2] = 0x14000000; for (int i = 0; i < 6; i++) cmd[3 + i] = h[i]; return;
    }
    if (id == 0x15) { float f = 14.375f; cmd[0] = HDR(id, 2, 0); cmd[1] = RES_OK; memcpy(&cmd[2], &f, 4); return; }
    if (id == 0x16) {                              // for each axis: zero, one way, the other way (halfwords)
        static const s16 v[10] = { 0, 6700, -6700, 0, 6700, -6700, 0, 6700, -6700, 0 };
        cmd[0] = HDR(id, 6, 0); cmd[1] = RES_OK; for (int i = 0; i < 5; i++) cmd[2 + i] = (u16)v[2 * i] | (u32)(u16)v[2 * i + 1] << 16; return;
    }
    if (id >= 0x11 && id <= 0x14) { plain(cmd); return; }
    unknown("hid:USER", cmd);
}
static void event_answer(u32 *cmd, u32 *h) { if (!*h) *h = k_new_handle(k_alloc(KO_EVENT)); cmd[0] = HDR(cmd[0] >> 16, 1, 2); cmd[1] = RES_OK; cmd[2] = 0; cmd[3] = *h; }
static void ir_handle(struct KThread *t, u32 *cmd, KObject *s) { (void)t; (void)s; static u32 e[3]; u32 id = cmd[0] >> 16; if (id >= 0xA && id <= 0xC) event_answer(cmd, &e[id - 0xA]); else unknown("ir:USER", cmd); }

static const Service services[] = {
    { "srv:", srv_handle, 0 }, { "fs:USER", fs_user_handle, 0 }, { "APT:U", apt_handle, 0 }, { "APT:A", apt_handle, 0 }, { "APT:S", apt_handle, 0 },
    { "err:f", err_handle, 0 }, { "gsp::Gpu", gsp_handle, 0 }, { "dsp::DSP", dsp_handle, 0 }, { "hid:USER", hid_handle, 0 }, { "hid:SPVR", hid_handle, 0 },
    { "cfg:u", cfg_handle, 0 }, { "cfg:s", cfg_handle, 0 }, { "cfg:i", cfg_handle, 0 }, { "ir:USER", ir_handle, 0 },
#define O(n) { n, other_handle, 0 }
    O("gsp::Lcd"), O("ndm:u"), O("nfc:u"), O("ptm:u"), O("ac:u"), O("frd:u"), O("cecd:u"), O("boss:U"), O("soc:U"), O("cam:u"), O("dlp:FKCL"), O("dlp:SRVR"), O("http:C"),
    O("ldr:ro"), O("mic:u"), O("news:u"), O("nwm::UDS"), O("ssl:C"), O("y2r:u"), O("pxi:dev"), O("$hioFIO"), O("$hostio0"), O("$hostio1"),
};
const Service *svc_find(const char *n) { for (u32 i = 0; i < sizeof services / sizeof *services; i++) if (!strcmp(services[i].name, n)) return &services[i]; return 0; }
