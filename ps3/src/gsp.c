// The 3DS's graphics service: the queue the game puts its graphics commands in, the interrupts it waits for, and
// which picture each screen shows. After 3DNewLand's native/runtime/gsp.c (GPL-3.0-or-later).
#include "g3.h"
#include "rsx.h"
#include <malloc.h>
#include <stdio.h>
#include <sys/systime.h>
#include <ppu-lv2.h>
#include <lv2/mutex.h>
#include <lv2/cond.h>
enum { IRQ_PSC0, IRQ_PSC1, IRQ_VBLANK_TOP, IRQ_VBLANK_BOTTOM, IRQ_PPF, IRQ_P3D, IRQ_DMA };
#define QUEUES 4
static sys_lwmutex_t G, I; static sys_lwcond_t work, idle; static int have;
static KObject *shared, *events[QUEUES]; static int nthreads, busy, asked, show, again;
static u32 lcd[0x200 / 4], swaps[2]; u32 g_frames;
typedef struct { u32 addr, stride, format; } Screen;
static Screen screens[2];
static void lock(void) { sysLwMutexLock(&G, 0); }
static void unlock(void) { sysLwMutexUnlock(&G); }
static u32 sh(void) { return shared ? shared->addr : 0; }
static u32 *head(int q) { return P(sh() + 0x800 + 0x200 * q); }   // byte 0 first, byte 1 count: as the 3DS counts bytes

// The game's threads change these words too, with ldrex/strex: every change here is one exchange of the whole word
// One of ours at a time puts an interrupt in (I): the screens' tick and the graphics worker once took the same place, the
// tick's went over the worker's, and the game waited for ever for a list that was done. The tick's leave room for the rest.
static void interrupt(int id) {
    if (!sh()) return;
    int tick = id == IRQ_VBLANK_TOP || id == IRQ_VBLANK_BOTTOM;
    for (int t = 0; t < nthreads; t++) {
        u32 q = sh() + 0x40 * t, *h = P(q), old, nw; sysLwMutexLock(&I, 0);
        do {
            old = *(volatile u32 *)h; u32 first = old & 0xff, count = old >> 8 & 0xff;
            if (tick && count >= 0x18) break;
            if (count >= 0x34) nw = old | 0x10000; else { wr8(q + 0xC + (first + count) % 0x34, id); nw = (old & ~0xff00u) | (count + 1) << 8; }
        } while (!__sync_bool_compare_and_swap(h, old, nw));
        sysLwMutexUnlock(&I);
        if (events[t]) k_signal(events[t]);
    }
}
static void take_screen(int s) {
    for (int t = 0; t < nthreads; t++) {
        u32 b = sh() + 0x200 + 0x80 * t + (s ? 0x40 : 0), *h = P(b), old, e; Screen n;
        do { old = *(volatile u32 *)h; if (!(old & 0xff00)) break; e = b + 4 + 0x1C * (old & 1); n = (Screen){ rd32(e + 4), rd32(e + 12), rd32(e + 16) & 7 }; } while (!__sync_bool_compare_and_swap(h, old, old & ~0xff00u));
        if (!(old & 0xff00)) continue;
        if (screens[s].addr != n.addr) { show = 1; if (!s) g_frames++; }
        screens[s] = n; swaps[s]++;
    }
}
static int waiting(void) { int n = busy; if (sh()) for (int q = 0; q < nthreads; q++) n += *(volatile u32 *)head(q) >> 8 & 0xff; return n; }
static u64 taken_at; static u32 taken, late, times;
void gsp_vblank(void) {
    if (!have) return;
    lock(); int behind = waiting() > 8; unlock();
    static int trace = -1; static u64 last; if (trace < 0) { FILE *f = fopen("/dev_hdd0/game/SM3LPS301/USRDIR/debug/clock.txt", "r"); trace = f != 0; if (f) fclose(f); }
    if (trace && sh() && times % 1200 < 60) { u64 t = k_us(); u32 p = 0; for (int i = 0; i < nthreads; i++) p |= *(volatile u32 *)P(sh() + 0x200 + 0x80 * i) >> 8 & 0xff; k_log("refresh +%u us: a picture %s, %d commands wait, %u taken", (u32)(t - last), p ? "is there" : "is not there", waiting(), g_frames); }
    last = k_us(); times++;
    if (behind || !sh()) return;                 // the game keeps the pace of the graphics
    take_screen(0); take_screen(1); if (show) { lock(); asked = 1; sysLwCondSignal(&work); unlock(); } interrupt(IRQ_VBLANK_TOP); interrupt(IRQ_VBLANK_BOTTOM);
}
// The game shows a picture at every second refresh of its screen. On a clock that never waits, one that comes a little late
// is only taken at the refresh after, and the next one is late from the start: 34 ms of work became 50. So the refresh comes
// as soon as a late picture is there, and the clock goes on from it. Never early: two refreshes since the last one have passed.
int gsp_late(void) {
    if (!have || !sh()) return 0; u64 t = k_us(); if (taken != g_frames) { taken = g_frames; taken_at = t; return 0; }
    if (t - taken_at < 33333 || t - taken_at > 200000) return 0;
    int there = 0; for (int i = 0; i < nthreads; i++) there |= *(volatile u32 *)P(sh() + 0x200 + 0x80 * i) >> 8 & 0xff;
    if (!there) return 0; lock(); int n = waiting(); unlock(); if (n > 8) return 0; late++; return 1;
}
void gsp_redraw(void) { if (!have) return; lock(); again = asked = 1; sysLwCondSignal(&work); unlock(); }
int gsp_screen(int s, u32 *addr, u32 *stride, u32 *format) { *addr = screens[s].addr; *stride = screens[s].stride; *format = screens[s].format; return *addr != 0; }

// A list of drawing commands is copied when the game queues it: it uses the memory again long before we get to it
static struct { u32 va, size, *data; } lists[QUEUES][15];
void gsp_enqueue_hook(Cpu *c) {
    u32 q = rd32(c->r[0]), cmd = c->r[1]; if (!q || !have) return;
    struct KThread *t = (struct KThread *)c;
    if (rd8(q + 1) >= 15) {
        k_outside(t); lock();
        for (int i = 0; i < 400 && rd8(q + 1) >= 15; i++) { asked = 1; sysLwCondSignal(&work); sysLwCondWait(&idle, 1000); }
        unlock(); k_inside(t);
    }
    if (rd8(cmd) != 1) return;
    u32 h = *(volatile u32 *)P(q), n = h >> 8 & 0xff, slot = ((h & 0xff) + n) % 15, va = rd32(cmd + 4), size = rd32(cmd + 8); int k = (int)((q - sh() - 0x800) / 0x200);
    if (n >= 15 || k < 0 || k >= QUEUES) return;
    u32 *d = memalign(16, (size + 15) & ~15u); if (!d) k_fatal("out of memory (a list of %u bytes)", size);
    memcpy(d, P(va), size); lock(); if (lists[k][slot].data) free(lists[k][slot].data);
    lists[k][slot].va = va; lists[k][slot].size = size; lists[k][slot].data = d; unlock();
}
static int next(u32 w[8], u32 **list) {
    for (int t = 0; t < nthreads; t++) {
        u32 q = sh() + 0x800 + 0x200 * t, *h = P(q), old, nw; int slot = 0;
        do {
            old = *(volatile u32 *)h; u32 first = old & 0xff, count = old >> 8 & 0xff; if (!count) break;
            slot = first % 15; memcpy(w, P(q + 0x20 + 0x20 * slot), 32); nw = (old & 0xffff0000u) | (count - 1) << 8 | (first + 1) % 15;
        } while (!__sync_bool_compare_and_swap(h, old, nw));
        if (!(old >> 8 & 0xff)) continue;
        *list = 0;
        if ((w[0] & 0xff) == 1 && lists[t][slot].data) { u32 *d = lists[t][slot].data; lists[t][slot].data = 0; if (lists[t][slot].va == w[1] && lists[t][slot].size == w[2]) *list = d; else free(d); }
        return 1;
    }
    return 0;
}
static int run(const u32 *w, u32 *list) {
    TR("gx %02x %08x %08x %08x %08x %08x %08x %08x", w[0] & 0xff, w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
    switch (w[0] & 0xff) {
    case 0: g_copy(w[2], w[1], w[3]); return IRQ_DMA;
    case 1: gpu_list(list ? list : P(w[1]), w[1], w[2]); if (list) free(list); return IRQ_P3D;
    case 2: if (w[1]) gpu_fill(w[1], w[3], w[2], w[7] & 0xffff); if (w[4]) gpu_fill(w[4], w[6], w[5], w[7] >> 16); return w[1] ? IRQ_PSC0 : w[4] ? IRQ_PSC1 : -1;
    case 3: gpu_transfer(w[1], w[2], w[3], w[4], w[5]); return IRQ_PPF;
    case 4: gpu_copy(w[1], w[2], w[3], w[4], w[5]); return IRQ_PPF;
    default: return -1;
    }
}
// debug/console.txt: all of the drawing takes that many tenths more of its own time, to try a slow machine out on a fast one
static u32 more; static void slow_down(u64 worked, u64 waited) { static u64 owed; if (!more || waited > worked) return; owed += (worked - waited) * more / 10; if (owed > 79800) { sysUsleep(owed * 10 / 798); owed = 0; } }
static void worker(void *p) {
    (void)p; gpu_init(); FILE *f = fopen("/dev_hdd0/game/SM3LPS301/USRDIR/debug/console.txt", "r"); if (f) { if (fscanf(f, "%u", &more) != 1 || more > 200) more = 0; fclose(f); k_log("drawing takes %u tenths longer, as asked", more); }
    lock();
    for (;;) {
        u32 w[8], *list;
        if (show) { show = again = 0; unlock(); u64 t = k_tb(), f = rsx_flip_waited; gpu_show(screens[0].addr, screens[1].addr); slow_down(k_tb() - t, rsx_flip_waited - f); gpu_worked(k_tb() - t); lock(); }
        else if (again) { again = 0; unlock(); gpu_redraw(); lock(); }
        if (!sh() || !next(w, &list)) { asked = 0; sysLwCondSignalAll(&idle); while (!asked) { unlock(); int soon = gpu_waits(); lock(); if (!asked) sysLwCondWait(&work, soon ? 1000 : 0); } continue; }
        busy = 1; unlock(); u64 t = k_tb(), f = rsx_flip_waited; int irq = run(w, list); slow_down(k_tb() - t, rsx_flip_waited - f); gpu_worked(k_tb() - t); if (irq >= 0) interrupt(irq); lock(); busy = 0; sysLwCondSignalAll(&idle);
    }
}
void gsp_handle(struct KThread *t, u32 *cmd, KObject *s) {
    (void)s; u32 id = cmd[0] >> 16;
    if (!have) {
        sys_lwmutex_attr_t a; memset(&a, 0, sizeof a); a.attr_protocol = SYS_LWMUTEX_ATTR_PROTOCOL; a.attr_recursive = SYS_LWMUTEX_ATTR_RECURSIVE; a.name[0] = 'G'; sysLwMutexCreate(&G, &a); a.name[0] = 'I'; sysLwMutexCreate(&I, &a);
        sys_lwcond_attr_t c; memset(&c, 0, sizeof c); c.name[0] = 'w'; sysLwCondCreate(&work, &G, &c); c.name[0] = 'i'; sysLwCondCreate(&idle, &G, &c);
        have = 1; k_host_thread(worker, 0, 1001, 0x20000, "graphics");
    }
    switch (id) {
    case 0x01: case 0x02: {                                 // the screens' registers
        u32 off = cmd[1], size = cmd[2], from = cmd[4], mask = id == 2 ? cmd[6] : 0;
        for (u32 i = 0; i + 4 <= size; i += 4) if (off + i >= 0x400400 && off + i < 0x400600) { u32 *r = &lcd[(off + i - 0x400400) / 4], m = mask ? rd32(mask + i) : ~0u; *r = (*r & ~m) | (rd32(from + i) & m); }
        for (int k = 0; k < 2; k++) if (off >= 0x400400u + 0x100 * k && off < 0x400500u + 0x100 * k) { u32 *b = lcd + 0x40 * k, pa = b[0x78 / 4] & 1 ? b[0x6C / 4] : b[0x68 / 4]; if (pa) screens[k] = (Screen){ pa_to_va(pa), b[0x90 / 4], b[0x70 / 4] & 7 }; }
        cmd[0] = HDR(id, 1, 0); cmd[1] = RES_OK; return;
    }
    case 0x18:                                              // both screens, for a copy of them behind a system window (no second eye)
        cmd[0] = HDR(id, 9, 0); cmd[1] = RES_OK;
        for (int k = 0; k < 2; k++) { cmd[2 + 4 * k] = cmd[3 + 4 * k] = screens[k].addr; cmd[4 + 4 * k] = screens[k].format; cmd[5 + 4 * k] = screens[k].stride; }
        k_log("the screens are copied: %08x %08x", cmd[2], cmd[6]); return;
    case 0x04: { u32 off = cmd[1], size = cmd[2], to = cmd[0x41]; for (u32 i = 0; to && i + 4 <= size; i += 4) wr32(to + i, off + i >= 0x400400 && off + i < 0x400600 ? lcd[(off + i - 0x400400) / 4] : 0); cmd[0] = HDR(id, 1, 0); cmd[1] = RES_OK; return; }
    case 0x05: { int k = cmd[1] & 1; screens[k] = (Screen){ cmd[3], cmd[5], cmd[6] & 7 }; cmd[0] = HDR(5, 1, 0); cmd[1] = RES_OK; return; }
    case 0x0C: lock(); asked = 1; sysLwCondSignal(&work); unlock(); cmd[0] = HDR(id, 1, 0); cmd[1] = RES_OK; return;
    case 0x13: {
        int first = !shared; if (first) { shared = k_keep(k_alloc(KO_SHMEM)); shared->size = 0x1000; }
        int i = nthreads < QUEUES ? nthreads : QUEUES - 1; events[i] = k_keep(k_obj(t, cmd[3])); nthreads = i + 1;
        cmd[0] = HDR(id, 2, 2); cmd[1] = first ? 0x2A07 : RES_OK; cmd[2] = i; cmd[3] = 0x04000000; cmd[4] = k_new_handle(shared); return;
    }
    case 0x08: case 0x09: case 0x0B: case 0x10: case 0x14: case 0x16: case 0x17: case 0x19: case 0x1A: case 0x1E: case 0x1F: cmd[0] = HDR(id, 1, 0); cmd[1] = RES_OK; return;
    default: k_log("gsp::Gpu: request %08x is answered with nothing", cmd[0]); cmd[0] = HDR(id, 1, 0); cmd[1] = RES_OK;
    }
}
void gsp_status(void) { k_log("graphics: %u pictures, top screen changed %u times, bottom %u, %d commands wait, %u refreshes for a late picture", g_frames, swaps[0], swaps[1], have ? waiting() : 0, late); }
