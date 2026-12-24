// The 3DS's kernel for the game: threads, waiting, memory and system calls.
// After 3DNewLand's native/runtime/kernel.c (GPL-3.0-or-later). Each of the game's threads is a thread of the PS3, and
// one runs at a time, the one with the highest priority that can, as on the one core the game has on a 3DS.
#include "g3.h"
#include "mods.h"
#include <ppu-lv2.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/thread.h>
#include <sys/tty.h>
#include <sys/file.h>
#include <sys/process.h>
#include <sys/systime.h>
#include <lv2/mutex.h>
#include <lv2/cond.h>

int g_trace;
#define TB_HZ 79800000ull
static u64 tb0;
static inline u64 tb(void) { u64 t; __asm__ volatile("1: mftb %0; cmpldi 7,%0,0; beq- 7,1b" : "=r"(t) : : "cr7"); return t; }
u64 k_us(void) { return (tb() - tb0) * 10 / (TB_HZ / 100000); }
#define TICK_HZ 268111856ull
u64 k_ticks(void) { u64 t = tb() - tb0; return t / TB_HZ * TICK_HZ + t % TB_HZ * TICK_HZ / TB_HZ; }

// ---- the log: also USRDIR/log.txt, which a player can send. A file that grew too long is left as it is
static s32 log_file = -1; static u32 log_size;
void k_log_open(void) { if (sysFsOpen("/dev_hdd0/game/SM3LPS301/USRDIR/log.txt", SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &log_file, 0, 0)) log_file = -1; else sysFsChmod("/dev_hdd0/game/SM3LPS301/USRDIR/log.txt", 0666); }
void k_log(const char *fmt, ...) {
    char b[600]; u32 w; u64 us = k_us(); int n = snprintf(b, sizeof b, "[%u.%03u] ", (u32)(us / 1000000), (u32)(us / 1000 % 1000));
    va_list v; va_start(v, fmt); n += vsnprintf(b + n, sizeof b - n - 2, fmt, v); va_end(v);
    if (n > (int)sizeof b - 2) n = sizeof b - 2;
    b[n++] = '\n'; sysTtyWrite(1, b, n, &w); u64 wrote; if (log_file >= 0 && log_size < 2 << 20) { log_size += n; sysFsWrite(log_file, b, n, &wrote); }
}
void k_fatal(const char *fmt, ...) {
    char b[500]; va_list v; va_start(v, fmt); vsnprintf(b, sizeof b, fmt, v); va_end(v);
    k_log("STOPPED: %s", b); k_report(); sysSleep(1); sysProcessExit(1); for (;;) {}
}

// ---- threads
enum { T_FREE, T_READY, T_RUNNING, T_WAITING, T_OUTSIDE, T_DONE };
typedef struct KThread {
    Cpu cpu;
    int index, state, prio, stop; u32 seq;       // stop: a more important thread can run
    KObject *obj; u32 host;
    KObject *wait[64]; int nwait, all, got; u32 res; u32 arb;   // what it waits for, and how that went
    sys_lwcond_t go; int has_cond;
    u32 svc, svc_pc, ipc; const char *with;
    sys_ppu_thread_t id; void *stack; u32 stack_size;
} KThread;
static KThread threads[MAX_THREADS];
static sys_lwmutex_t K;
static KThread *running; static u32 seq;
static void lock(void) { sysLwMutexLock(&K, 0); }
static void unlock(void) { sysLwMutexUnlock(&K); }
int k_index(KThread *t) { return t ? t->index : -1; }
Cpu *k_cpu(KThread *t) { return &t->cpu; }
u32 k_tls(KThread *t) { return t->cpu.tls; }

static KThread *best(void) {
    KThread *b = 0;
    for (int i = 0; i < MAX_THREADS; i++) { KThread *t = &threads[i]; if (t->state == T_READY && (!b || t->prio < b->prio || (t->prio == b->prio && (s32)(t->seq - b->seq) < 0))) b = t; }
    return b;
}
volatile int k_paused; u64 k_ran; static u64 ran_from;
static void pick(void) {                          // nobody runs: the next one does
    if (running || k_paused) return;
    KThread *b = best(); if (!b) return;
    b->state = T_RUNNING; b->stop = 0; running = b; ran_from = k_tb(); sysLwCondSignal(&b->go);
}
static void ready(KThread *t) {                   // it can run again
    t->state = T_READY; t->seq = ++seq;
    if (running && running->prio > t->prio) running->stop = 1;
    pick();
}
static void leave(KThread *t, int state) { t->state = state; if (running == t) { k_ran += k_tb() - ran_from; running = 0; pick(); } }
static void turn(KThread *t) { while (t->state != T_RUNNING) sysLwCondWait(&t->go, 0); }
static void yield_to_better(KThread *t) {
    KThread *b = best(); t->stop = 0;
    if (!b || b->prio >= t->prio) return;
    t->seq = seq - 0x40000000; t->state = T_READY; k_ran += k_tb() - ran_from; running = 0; pick(); turn(t);   // first in line among its equals
}
void k_outside(KThread *t) { lock(); leave(t, T_OUTSIDE); unlock(); }
void k_inside(KThread *t) { lock(); ready(t); turn(t); unlock(); }

// ---- objects and handles
#define MAX_HANDLES 2048
static KObject *handles[MAX_HANDLES]; static u32 next_handle = 4;
KObject *k_alloc(KType type) { KObject *o = calloc(1, sizeof *o); if (!o) k_fatal("out of memory (a kernel object)"); o->type = type; return o; }
KObject *k_keep(KObject *o) { if (o) __sync_fetch_and_add(&o->refs, 1); return o; }
static void drop(KObject *o) {
    if (__sync_sub_and_fetch(&o->refs, 1) > 0) return;
    if (o->type == KO_SESSION && o->svc->closed) o->svc->closed(o);
    if (o->type == KO_TIMER) o->armed = 0; else free(o);   // (the timers' list has it still)
}
u32 k_new_handle(KObject *o) {
    lock();
    for (int i = 0; i < MAX_HANDLES; i++, next_handle++) {
        u32 s = next_handle % MAX_HANDLES; if (!s || handles[s]) continue;
        next_handle++; handles[s] = k_keep(o); unlock(); return 0x1000 + s;
    }
    unlock(); k_fatal("out of handles");
}
KObject *k_obj(KThread *t, u32 h) {
    if (h == 0xFFFF8000u) return t ? t->obj : 0;
    return h > 0x1000 && h < 0x1000 + MAX_HANDLES ? handles[h - 0x1000] : 0;
}
u32 k_session(const char *name) { const Service *s = svc_find(name); if (!s) return 0; KObject *o = k_alloc(KO_SESSION); o->svc = s; return k_new_handle(o); }

// ---- waiting
static int is_ready(KObject *o, KThread *t) {
    switch (o->type) {
    case KO_EVENT: case KO_TIMER: return o->signaled;
    case KO_SEMAPHORE: return o->count > 0;
    case KO_MUTEX: return !o->owner || o->owner == t;
    case KO_THREAD: return !o->thread;
    default: return 0;
    }
}
static void take(KObject *o, KThread *t) {
    switch (o->type) {
    case KO_EVENT: case KO_TIMER: if (!o->reset_type) o->signaled = 0; break;
    case KO_SEMAPHORE: o->count--; break;
    case KO_MUTEX: o->owner = t; o->locks++; break;
    default: break;
    }
}
static int try_wait(KThread *t) {                 // everything (or anything) it waits for is there: taken
    if (t->all) {
        for (int i = 0; i < t->nwait; i++) if (!is_ready(t->wait[i], t)) return 0;
        for (int i = 0; i < t->nwait; i++) take(t->wait[i], t);
        t->got = 0; t->res = RES_OK; return 1;
    }
    for (int i = 0; i < t->nwait; i++) if (is_ready(t->wait[i], t)) { take(t->wait[i], t); t->got = i; t->res = RES_OK; return 1; }
    return 0;
}
static void wake(KObject *o) {                    // the most important waiter first, as long as there is something to take
    for (u64 done = 0;;) {
        KThread *b = 0;
        for (int i = 0; i < MAX_THREADS; i++) {
            KThread *t = &threads[i]; if (t->state != T_WAITING || done >> i & 1) continue;
            for (int k = 0; k < t->nwait; k++) if (t->wait[k] == o) { if (!b || t->prio < b->prio || (t->prio == b->prio && (s32)(t->seq - b->seq) < 0)) b = t; break; }
        }
        if (!b) return;
        done |= 1ull << b->index;
        if (try_wait(b)) { b->nwait = 0; ready(b); }
    }
}
static void park(KThread *t, s64 ns) {            // waits (nwait, arb or only the time), ns < 0: for ever
    u64 end = ns < 0 ? 0 : k_us() + (u64)ns / 1000 + 1;
    t->res = RES_TIMEOUT; t->got = -1; t->seq = ++seq; leave(t, T_WAITING);
    while (t->state == T_WAITING) {
        if (ns < 0) { sysLwCondWait(&t->go, 0); continue; }
        u64 now = k_us(); if (now >= end) { t->nwait = 0; t->arb = 0; ready(t); break; }
        sysLwCondWait(&t->go, end - now);
    }
    turn(t);
}
static u32 wait_n(KThread *t, const u32 *hs, int n, int all, s64 ns, s32 *index) {
    lock(); KObject *held[64];
    for (int i = 0; i < n; i++) if (!(t->wait[i] = k_obj(t, hs[i]))) { unlock(); *index = -1; return RES_BAD_HANDLE; }
    t->nwait = n; t->all = all;
    if (!try_wait(t)) {
        t->res = RES_TIMEOUT; t->got = -1;
        if (ns) { for (int i = 0; i < n; i++) held[i] = k_keep(t->wait[i]); park(t, ns); for (int i = 0; i < n; i++) drop(held[i]); }
    }
    t->nwait = 0; *index = t->got; u32 r = t->res; unlock(); return r;
}
void k_signal(KObject *o) { lock(); o->signaled = 1; wake(o); if (o->reset_type == 2) o->signaled = 0; unlock(); }

// ---- making and ending threads
static u32 exits;
static void finish(KThread *t) {
    lock(); KObject *o = t->obj; o->thread = 0; wake(o); drop(o); t->obj = 0; leave(t, T_DONE); exits++; unlock(); sysThreadExit(0);
}
static void thread_main(void *p) {
    KThread *t = p;
    lock(); turn(t); unlock();
    guest_enter(&t->cpu, t->host);
    finish(t);
}
static KThread *new_thread(u32 entry, int prio, u32 arg, u32 sp, u32 stack) {
    u32 host = host_of(entry); if (!host) k_fatal("a thread starts at %08x, where there is no code of the game", entry);
    lock(); KThread *t = 0;
    for (int i = 0; i < MAX_THREADS && !t; i++) if (threads[i].state == T_FREE || threads[i].state == T_DONE) t = &threads[i];
    if (!t) { unlock(); k_fatal("too many threads"); }
    sys_lwcond_t go = t->go; int had = t->has_cond;
    memset(t, 0, sizeof *t); t->index = (int)(t - threads); t->go = go; t->has_cond = 1;
    if (!had) { sys_lwcond_attr_t a; memset(&a, 0, sizeof a); a.name[0] = 'g'; sysLwCondCreate(&t->go, &K, &a); }
    t->prio = prio; t->host = host; t->obj = k_keep(k_alloc(KO_THREAD)); t->obj->thread = t;
    t->cpu.tls = VA_TLS + 0x200u * t->index; memset(P(t->cpu.tls), 0, 0x200);
    t->cpu.r[0] = arg; t->cpu.r[13] = sp; t->cpu.r[14] = 0xFFFFFFF0u; t->cpu.pc = entry; t->stack_size = stack; t->state = T_OUTSIDE;
    unlock();
    char name[16]; snprintf(name, sizeof name, "game %d", t->index);
    int e = sysThreadCreate(&t->id, thread_main, t, 1002, stack, 0, name);
    if (e) k_fatal("the PS3 makes no more threads (%x)", e);
    return t;
}
int k_run_main(u32 entry, int prio) {
    KThread *t = new_thread(entry, prio, 0, VA_STACK_TOP, 0x40000);
    lock(); ready(t); unlock(); return 0;
}
typedef struct { void (*fn)(void *); void *arg; } HostStart;
static void host_main(void *p) { HostStart s = *(HostStart *)p; free(p); s.fn(s.arg); sysThreadExit(0); }
void k_host_thread(void (*fn)(void *), void *arg, int prio, u32 stack, const char *name) {
    HostStart *s = malloc(sizeof *s); s->fn = fn; s->arg = arg; sys_ppu_thread_t id;
    if (sysThreadCreate(&id, host_main, s, prio, stack, 0, (char *)name)) k_fatal("no thread for %s", name);
}

// ---- memory
typedef struct { u32 base, size, perm, state; } Region;
static Region regions[64]; static int nregions; static u32 linear_next = VA_LINEAR;
void k_region(u32 base, u32 size, u32 perm, u32 state) {
    size = (size + 0xfff) & ~0xfffu; if (!size) return;
    for (int i = 0; i < nregions; i++) if (regions[i].base + regions[i].size == base && regions[i].state == state && regions[i].perm == perm) { regions[i].size += size; return; }
    if (nregions < 64) regions[nregions++] = (Region){ base, size, perm, state };
}
static void query(u32 a, u32 *r) {
    u32 lo = 0, hi = 0xFFFFFFFFu;
    for (int i = 0; i < nregions; i++) {
        Region *g = &regions[i];
        if (a >= g->base && a - g->base < g->size) { r[1] = g->base; r[2] = g->size; r[3] = g->perm; r[4] = g->state; return; }
        if (g->base + g->size <= a && g->base + g->size > lo) lo = g->base + g->size;
        if (g->base > a && g->base - 1 < hi) hi = g->base - 1;
    }
    r[1] = lo; r[2] = hi - lo + 1; r[3] = r[4] = 0;
}

// ---- timers
static KObject *timers[32]; static int ntimers; static sys_lwcond_t timer_go;
static void timer_main(void *p) {
    (void)p; lock();
    for (;;) {
        u64 now = k_us(), next = ~0ull;
        for (int i = 0; i < ntimers; i++) {
            KObject *o = timers[i]; if (!o->armed) continue;
            if (o->due <= now) {
                if (o->interval) { o->due += o->interval; if (o->due < now) o->due = now + o->interval; } else o->armed = 0;
                o->signaled = 1; wake(o); if (o->reset_type == 2) o->signaled = 0;
            }
            if (o->armed && o->due < next) next = o->due;
        }
        now = k_us(); sysLwCondWait(&timer_go, next == ~0ull ? 0 : next > now ? next - now : 1);
    }
}

// ---- system calls
#define NS(lo, hi) ((s64)((u64)(hi) << 32 | (lo)))
static void svc(KThread *t, u32 num, u32 pc) {
    u32 *r = t->cpu.r;
    switch (num) {
    case 0x01: {                                  // ControlMemory
        u32 op = r[0], size = (r[3] + 0xfff) & ~0xfffu, out = r[1];
        if ((op & 0xff) == 3) {
            if (!(op & 0x10000)) k_fatal("the game asks for ordinary memory (%x bytes at %08x)", size, r[1]);
            if (linear_next + size > VA_LINEAR + g_linear_size) k_fatal("the game asks for %x bytes, more than there is", size);
            out = linear_next; linear_next += size; k_region(out, size, 3, 7);
        } else if ((op & 0xff) == 1 && r[1] && size) memset(P(r[1]), 0, size);
        k_log("memory: op %x, %08x, %u KB -> %08x", op, r[1], size >> 10, out);
        r[0] = RES_OK; r[1] = out; return;
    }
    case 0x02: query(r[2], r); r[0] = RES_OK; r[5] = 0; return;
    case 0x03: k_log("the game ends itself"); sysProcessExit(0); return;
    case 0x08: {                                  // CreateThread(prio, entry, arg, stack, core)
        KThread *n = new_thread(r[1], (int)r[0], r[2], r[3], 0x10000); u32 h = k_new_handle(n->obj);
        k_log("thread %d: starts at %08x, priority %d", n->index, r[1], n->prio);
        r[0] = RES_OK; r[1] = h; lock(); ready(n); unlock(); return;
    }
    case 0x09: finish(t); return;
    case 0x0A: {                                  // SleepThread
        s64 ns = NS(r[0], r[1]); lock();
        if (ns > 0) { t->nwait = 0; park(t, ns); } else { t->state = T_READY; t->seq = ++seq; running = 0; pick(); turn(t); }
        unlock(); return;
    }
    case 0x0B: { KObject *o = k_obj(t, r[1]); r[0] = o && o->type == KO_THREAD ? RES_OK : RES_BAD_HANDLE; r[1] = o && o->thread ? o->thread->prio : 0; return; }
    case 0x0C: { lock(); KObject *o = k_obj(t, r[0]); if (o && o->thread) { o->thread->prio = (int)r[1]; t->stop = 1; } unlock(); r[0] = o ? RES_OK : RES_BAD_HANDLE; return; }
    case 0x0D: case 0x0F: case 0x2C: r[0] = RES_OK; r[1] = 0; return;
    case 0x0E: case 0x10: case 0x20: case 0x70: r[0] = RES_OK; return;
    case 0x11: r[0] = 0; return;
    case 0x13: { KObject *o = k_alloc(KO_MUTEX); if (r[1]) { o->owner = t; o->locks = 1; } r[1] = k_new_handle(o); r[0] = RES_OK; return; }
    case 0x14: {
        lock(); KObject *o = k_obj(t, r[0]);
        if (o && o->type == KO_MUTEX && o->owner == t && --o->locks == 0) { o->owner = 0; wake(o); }
        unlock(); r[0] = o ? RES_OK : RES_BAD_HANDLE; return;
    }
    case 0x15: { KObject *o = k_alloc(KO_SEMAPHORE); o->count = (s32)r[1]; o->max = (s32)r[2]; r[1] = k_new_handle(o); r[0] = RES_OK; return; }
    case 0x16: {
        lock(); KObject *o = k_obj(t, r[1]); u32 was = 0;
        if (o && o->type == KO_SEMAPHORE) { was = (u32)o->count; o->count += (s32)r[2]; if (o->count > o->max) o->count = o->max; wake(o); }
        unlock(); r[0] = o ? RES_OK : RES_BAD_HANDLE; r[1] = was; return;
    }
    case 0x17: { KObject *o = k_alloc(KO_EVENT); o->reset_type = (int)r[1]; r[1] = k_new_handle(o); r[0] = RES_OK; return; }
    case 0x18: { KObject *o = k_obj(t, r[0]); if (o) k_signal(o); r[0] = o ? RES_OK : RES_BAD_HANDLE; return; }
    case 0x19: case 0x1D: { KObject *o = k_obj(t, r[0]); if (o) o->signaled = 0; r[0] = o ? RES_OK : RES_BAD_HANDLE; return; }
    case 0x1A: {
        KObject *o = k_alloc(KO_TIMER); o->reset_type = (int)r[1]; lock();
        if (ntimers == 32) { unlock(); k_fatal("too many timers"); }
        if (!ntimers) { sys_lwcond_attr_t a; memset(&a, 0, sizeof a); a.name[0] = 't'; sysLwCondCreate(&timer_go, &K, &a); k_host_thread(timer_main, 0, 900, 0x4000, "timers"); }
        timers[ntimers++] = o; unlock(); r[1] = k_new_handle(o); r[0] = RES_OK; return;
    }
    case 0x1B: {
        s64 first = NS(r[2], r[3]), every = NS(r[1], r[4]); lock(); KObject *o = k_obj(t, r[0]);
        if (o) { o->due = k_us() + (first > 0 ? first / 1000 : 0); o->interval = every > 0 ? every / 1000 : 0; o->armed = 1; o->signaled = 0; sysLwCondSignal(&timer_go); }
        unlock(); r[0] = o ? RES_OK : RES_BAD_HANDLE; return;
    }
    case 0x1C: { KObject *o = k_obj(t, r[0]); if (o) o->armed = 0; r[0] = o ? RES_OK : RES_BAD_HANDLE; return; }
    case 0x1E: { KObject *o = k_alloc(KO_SHMEM); o->addr = r[1]; o->size = r[2]; k_log("shared memory at %08x, %x bytes", r[1], r[2]); r[1] = k_new_handle(o); r[0] = RES_OK; return; }
    case 0x1F: {                                  // MapMemoryBlock(handle, address)
        KObject *o = k_obj(t, r[0]);
        if (o && o->type == KO_SHMEM && r[1] && r[1] != o->addr) {
            k_log("shared memory (%x bytes) mapped at %08x", o->size, r[1]);
            if ((r[1] < 0x10000000u || r[1] + o->size > VA_SHARED_END) && (r[1] < VA_LINEAR || r[1] + o->size > VA_TOP)) k_fatal("shared memory at %08x, where there is none", r[1]);
            if (o->addr) g_copy(r[1], o->addr, o->size);
            o->addr = r[1];
        }
        r[0] = o ? RES_OK : RES_BAD_HANDLE; return;
    }
    case 0x21: r[1] = k_new_handle(k_alloc(KO_ARBITER)); r[0] = RES_OK; return;
    case 0x22: {                                  // ArbitrateAddress(handle, address, type, value, ns)
        u32 a = r[1], type = r[2], res = RES_OK; s32 v = (s32)r[3]; s64 ns = NS(r[4], r[5]); lock();
        if (!type) {
            for (int n = 0; v < 0 || n < v; n++) {
                KThread *b = 0;
                for (int i = 0; i < MAX_THREADS; i++) { KThread *w = &threads[i]; if (w->state == T_WAITING && w->arb == a && (!b || w->prio < b->prio || (w->prio == b->prio && (s32)(w->seq - b->seq) < 0))) b = w; }
                if (!b) break;
                b->arb = 0; b->res = RES_OK; ready(b);
            }
        } else if ((s32)rd32(a) < v) {
            if (type == 2 || type == 4) wr32(a, rd32(a) - 1);
            t->nwait = 0; t->arb = a; park(t, type >= 3 ? ns : -1); res = t->res;
        }
        unlock(); r[0] = res; return;
    }
    case 0x23: {
        u32 h = r[0]; KObject *o = 0; lock(); if (h > 0x1000 && h < 0x1000 + MAX_HANDLES) { o = handles[h - 0x1000]; handles[h - 0x1000] = 0; }
        unlock(); if (o) drop(o); r[0] = RES_OK; return;
    }
    case 0x24: { s32 i; u32 h = r[0]; r[0] = wait_n(t, &h, 1, 0, NS(r[2], r[3]), &i); return; }
    case 0x25: {
        s32 i; u32 hs[64]; int n = (int)r[2]; if (n > 64) n = 64;
        for (int k = 0; k < n; k++) hs[k] = rd32(r[1] + 4 * k);
        r[0] = wait_n(t, hs, n, (int)r[3], NS(r[0], r[4]), &i); r[1] = (u32)i; return;
    }
    case 0x27: { KObject *o = k_obj(t, r[1]); r[1] = o ? k_new_handle(o) : 0; r[0] = o ? RES_OK : RES_BAD_HANDLE; return; }
    case 0x28: { u64 n = k_ticks(); r[0] = (u32)n; r[1] = (u32)(n >> 32); return; }
    case 0x29: r[0] = RES_OK; r[1] = r[2] = 0; return;
    case 0x2A: { u32 v = r[1] == 0 && r[2] == 1 ? linear_next - VA_LINEAR : 0; r[0] = RES_OK; r[1] = v; r[2] = 0; return; }
    case 0x2B: { u32 k = r[2], v = k == 0 || k == 2 ? linear_next - VA_LINEAR : k == 20 ? 0x20000000u - VA_LINEAR : 0; r[0] = RES_OK; r[1] = v; r[2] = 0; return; }
    case 0x2D: { char n[12]; g_get(n, r[1], 11); n[11] = 0; r[1] = k_session(n); r[0] = r[1] ? RES_OK : 0xD88007FAu; return; }
    case 0x32: {                                  // SendSyncRequest
        KObject *o = k_obj(t, r[0]); if (!o || o->type != KO_SESSION) { k_log("a request to nobody (%x) at %08x", r[0], pc); r[0] = RES_BAD_HANDLE; return; }
        u32 *cmd = P(t->cpu.tls + TLS_CMDBUF); t->with = o->svc->name; t->ipc = cmd[0];
        TR("[%d] %s %08x", t->index, o->svc->name, cmd[0]);
        k_keep(o); o->svc->handle(t, cmd, o); drop(o); t->with = 0; r[0] = RES_OK; return;
    }
    case 0x33: r[1] = k_new_handle(k_alloc(KO_PROCESS)); r[0] = RES_OK; return;
    case 0x35: r[0] = RES_OK; r[1] = 0x28; return;
    case 0x37: { KObject *o = k_obj(t, r[1]); r[0] = RES_OK; r[1] = o && o->thread ? 0x100u + o->thread->index : 0; return; }
    case 0x38: r[1] = k_new_handle(k_alloc(KO_RESLIMIT)); r[0] = RES_OK; return;
    case 0x3A: for (u32 i = 0; i < r[3]; i++) { wr32(r[0] + 8 * i, rd32(r[2] + 4 * i) == 1 ? linear_next - VA_LINEAR : 0); wr32(r[0] + 8 * i + 4, 0); } r[0] = RES_OK; return;
    case 0x3C:
        for (u32 a = r[13], n = 0; a < r[13] + 0x400 && a < 0x20000000u && n < 16; a += 4) if (host_of(rd32(a)) || (rd32(a) >= VA_IMAGE && rd32(a) < 0x3A2000u)) { k_log("  on its stack: %08x", rd32(a)); n++; }
        k_fatal("the game gave up (break %u) at %08x, from %08x: %08x %08x %08x", r[0], pc, r[14], r[1], r[2], r[3]);
    case 0x3D: { char s[256]; u32 n = r[1] > 255 ? 255 : r[1]; g_get(s, r[0], n); s[n] = 0; k_log("game: %s", s); r[0] = RES_OK; return; }
    default: k_fatal("system call %02x at %08x is not there", num, pc);
    }
}
void k_svc(Cpu *c, u32 pc, u32 num) {
    KThread *t = (KThread *)c; t->svc = num; t->svc_pc = pc;
    svc(t, num, pc);
    t->svc = 0;
    if (ODD(k_paused)) { lock(); if (k_paused && running == t) { t->state = T_READY; running = 0; turn(t); } unlock(); }     // the options are open
    if (ODD(t->stop)) { lock(); yield_to_better(t); unlock(); }
}

// ---- where the translation goes wrong, or asks for something of ours
void k_lost(Cpu *c, u32 to, u32 why) { k_fatal("%s: %08x (r14 %08x r0 %08x r1 %08x r13 %08x)", why ? "a case the game does not have" : "a call to where there is no code", to, c->r[14], c->r[0], c->r[1], c->r[13]); }
typedef struct { u32 owner, node, next; } Queued;
static Queued queued[MAX_THREADS];
static void note(Cpu *c, u32 owner, u32 node) {
    int ok = owner >= VA_IMAGE && owner < 0x20000000u && node >= VA_IMAGE && node < 0x20000000u;
    queued[((KThread *)c)->index] = ok ? (Queued){ owner, node, rd32(node + 0x14) } : (Queued){ 0 };
}
int k_hook(Cpu *c, u32 pc, u32 x) {              // at the addresses in tools/arm2ppc.py's HOOKS
    (void)x;
    switch (pc) {
    case 0x289464: gsp_enqueue_hook(c); return 0;
    // A job asked for while it is still in its queue cut the queue off and pointed at itself, and the next walk along it
    // never ended (3DNewLand's nl/screen.cpp found it): with the queue's lock held it is taken out of its place first.
    case 0x1fb0c8: if (c->r[0] >= VA_IMAGE && c->r[0] < 0x20000000u) note(c, rd32(c->r[0] + 0x68), c->r[1]); return 0;
    case 0x1fb0d0: note(c, c->r[0], c->r[1]); return 0;
    case 0x1fb0f8: {
        Queued *e = &queued[((KThread *)c)->index], q = *e; if (!q.node || q.owner != c->r[4] || q.node != c->r[5]) return 0;
        e->node = 0; u32 prev = 0, at = rd32(q.owner + 0x2c);
        for (int i = 0; at && i < 4096; i++) {
            if (at == q.node) { wr32(prev ? prev + 0x14 : q.owner + 0x2c, q.next); k_log("a job queued twice: mended"); return 0; }
            if (at < VA_IMAGE || at >= 0x20000000u) return 0;
            prev = at; at = rd32(at + 0x14);
        }
        return 0;
    }
    default: return mods_hook(c, ((KThread *)c)->index, pc);
    }
}
void k_report(void) {
    static const char *const names[] = { "free", "ready", "RUNNING", "waits", "outside", "ended" };
    for (int i = 0; i < MAX_THREADS; i++) {
        KThread *t = &threads[i]; if (t->state == T_FREE || t->state == T_DONE) continue;
        k_log("  thread %d: %s, priority %d, call %02x at %08x from %08x%s%s %08x", i, names[t->state], t->prio, t->svc, t->svc_pc, t->cpu.r[14], t->with ? ", asking " : "", t->with ? t->with : "", t->ipc);
    }
}

void k_init(void) {
    tb0 = tb(); sys_lwmutex_attr_t a; memset(&a, 0, sizeof a);
    a.attr_protocol = SYS_LWMUTEX_ATTR_PROTOCOL; a.attr_recursive = SYS_LWMUTEX_ATTR_RECURSIVE; a.name[0] = 'K';
    if (sysLwMutexCreate(&K, &a)) k_fatal("no lock for the kernel");
    // what a 3DS's kernel leaves for programs to read
    memset(P(VA_CONFIG), 0, 0x2000);
    wr8(VA_CONFIG + 2, 0x22); wr8(VA_CONFIG + 3, 2); wr32(VA_CONFIG + 4, 2); wr32(VA_CONFIG + 8, 0x00040130); wr32(VA_CONFIG + 0x10, 0x2B);
    wr8(VA_CONFIG + 0x14, 1); wr8(VA_CONFIG + 0x16, 1); wr32(VA_CONFIG + 0x40, g_linear_size); wr32(VA_CONFIG + 0x44, 0x02C00000); wr32(VA_CONFIG + 0x48, 0x01400000);
    wr32(VA_SHARED + 4, 1);
}
// nobody gets the turn (the one who has it stops at its next request)
void k_pause(int on) { lock(); k_paused = on; if (!on) pick(); unlock(); }
