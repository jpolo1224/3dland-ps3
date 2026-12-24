// Super Mario 3D Land for the PS3: what the parts of the runtime share.
// The 3DS's memory starts at 0x80000000 (memory.c): its address a is ours + 0x80000000. It is kept as big-endian words: the byte at
// address a is at a ^ 3, the halfword at a ^ 2, so words, the most common, need no swapping at all.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
#ifdef __cplusplus
extern "C" {
#endif
#define P(a) ((void *)(uintptr_t)((u32)(a) | 0x80000000u))   // the 3DS's address
#define H(a) ((void *)(uintptr_t)(u32)(a))                  // one of the PS3's, kept in 32 bits
int memory_open(void);                     // asks the PS3 for all of it; 0 when that fails
#define ODD(x) __builtin_expect(!!(x), 0)
static inline u32 rd8(u32 a) { return *(volatile u8 *)P(a ^ 3); }
static inline void wr8(u32 a, u32 v) { *(volatile u8 *)P(a ^ 3) = (u8)v; }
static inline u32 rd16(u32 a) { return ODD(a & 1) ? rd8(a) | rd8(a + 1) << 8 : *(volatile u16 *)P(a ^ 2); }
static inline void wr16(u32 a, u32 v) { if (ODD(a & 1)) { wr8(a, v); wr8(a + 1, v >> 8); } else *(volatile u16 *)P(a ^ 2) = (u16)v; }
static inline u32 rd32(u32 a) { return ODD(a & 3) ? rd8(a) | rd8(a + 1) << 8 | rd8(a + 2) << 16 | rd8(a + 3) << 24 : *(volatile u32 *)P(a); }
static inline void wr32(u32 a, u32 v) { if (ODD(a & 3)) { for (int i = 0; i < 4; i++) wr8(a + i, v >> 8 * i); } else *(volatile u32 *)P(a) = v; }
static inline float rdf(u32 a) { union { u32 u; float f; } x = { rd32(a) }; return x.f; }

// bytes in the 3DS's order <-> an ordinary buffer
void g_put(u32 to, const void *from, u32 n);
void g_get(void *to, u32 from, u32 n);
void g_swap_words(u32 at, u32 n);          // n bytes as a file has them -> as they are kept (both a multiple of 4)
void g_copy(u32 to, u32 from, u32 n);      // the 3DS's memory to itself

#define VA_IMAGE       0x00100000u
#define VA_IMAGE_END   0x00440000u
#define VA_STACK_TOP   0x10000000u
#define VA_LINEAR      0x14000000u
#define VA_VRAM        0x1F000000u
#define VA_VRAM_END    0x1F600000u
#define VA_DSPRAM      0x1FF00000u
#define VA_CONFIG      0x1FF80000u
#define VA_SHARED      0x1FF81000u
#define VA_TLS         0x1FF82000u         // 0x200 for each thread
#define VA_SHARED_END  0x10100000u         // from 0x10000000: blocks the game places by itself
#define VA_SHMEM       0x1FF86000u         // blocks the services share with the game when it names no address
#define VA_TOP         0x1FF90000u
extern u32 g_linear_size;
static inline u32 pa_to_va(u32 pa) { return pa >= 0x20000000u ? pa - 0x20000000u + VA_LINEAR : pa >= 0x18000000u && pa < 0x18600000u ? pa - 0x18000000u + VA_VRAM : pa; }

// a guest thread's registers; the translated code knows these offsets (r29)
typedef struct Cpu {
    u32 r[15], pc;                         // 0
    u32 pad0[4], excl_valid /* pad0 stays 0: a constant for the translation */, q, ge, pad1;  // 64: excl_valid 80, ge 88
    u32 s[32];                             // 96
    u32 fpscr, tls, tls_rw;                // 224
    u32 pad2[25], excl_addr, pad3;         // 336
    u64 excl_value;                        // 344
} Cpu;

// ---- glue.S
void guest_enter(Cpu *c, u32 host);        // runs translated code until it returns
// ---- log
void k_log_open(void);
void k_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void k_fatal(const char *fmt, ...) __attribute__((format(printf, 1, 2), noreturn));
extern int g_trace;
#define TR(...) do { if (g_trace) k_log(__VA_ARGS__); } while (0)

// ---- kernel.c
#define MAX_THREADS 32
#define RES_OK         0u
#define RES_TIMEOUT    0x09401BFEu
#define RES_BAD_HANDLE 0xD8E007F7u
#define TLS_CMDBUF     0x80u
typedef enum { KO_NONE, KO_EVENT, KO_SEMAPHORE, KO_MUTEX, KO_ARBITER, KO_THREAD, KO_SESSION, KO_SHMEM, KO_PROCESS, KO_RESLIMIT, KO_TIMER } KType;
struct KThread; struct KObject;
typedef struct Service {
    const char *name;
    void (*handle)(struct KThread *t, u32 *cmd, struct KObject *session);
    void (*closed)(struct KObject *session);
} Service;
typedef struct KObject {
    KType type; int refs;
    int signaled, reset_type;              // event, timer: 0 one wake-up, 1 stays, 2 pulse
    s32 count, max;                        // semaphore
    struct KThread *owner; int locks;      // mutex
    struct KThread *thread;
    const Service *svc; void *state;       // session
    u32 addr, size;                        // shared memory
    u64 due, interval; int armed;          // timer
} KObject;
void k_init(void);
u32 k_new_handle(KObject *o);              // takes a reference
KObject *k_alloc(KType t);                 // with no reference of its own
KObject *k_obj(struct KThread *t, u32 h);
KObject *k_keep(KObject *o);               // a reference for the host
void k_signal(KObject *o);
u32 k_session(const char *name);
int k_run_main(u32 entry, int prio);
void k_region(u32 base, u32 size, u32 perm, u32 state);
void k_outside(struct KThread *t);         // a guest thread waits for something outside the kernel: others run
void k_inside(struct KThread *t);
int k_index(struct KThread *t);
Cpu *k_cpu(struct KThread *t);
u32 k_tls(struct KThread *t);
static inline u64 k_tb(void) { u64 t; do __asm__ volatile("mftb %0" : "=r"(t)); while (!(u32)t); return t; }   // 79.8 a microsecond
extern u64 k_ran;                          // how long the game's own code ran (k_tb)
u64 k_us(void);                            // microseconds since the start
u64 k_ticks(void);                         // the 3DS's clock, 268 MHz
void k_report(void);                       // what every thread is doing
void k_host_thread(void (*fn)(void *), void *arg, int prio, u32 stack, const char *name);
u32 host_of(u32 pc);                       // the translated function at an address, 0 if there is none
// ---- services.c, fs.c, gsp.c, dsp.c, input.c
#define HDR(id, normal, translate) (((u32)(id) << 16) | ((normal) << 6) | (translate))
const Service *svc_find(const char *name);
void fs_user_handle(struct KThread *t, u32 *cmd, KObject *s);
int  fs_open_game(const char *path);       // finds the program and the files in it; 0 when it is there
int  fs_load_code(void);                   // puts the program in memory
void gsp_handle(struct KThread *t, u32 *cmd, KObject *s);
void gsp_vblank(void); int gsp_late(void);
void gsp_enqueue_hook(Cpu *c);
void dsp_handle(struct KThread *t, u32 *cmd, KObject *s);
void input_bind(KObject *shared, KObject *event);
void input_update(void);
// ---- gpu.c
void k_pause(int on); extern volatile int k_paused;       // the game's threads stop at their next system call
void gsp_redraw(void);                      // the picture again, with what is over it
int gpu_waits(void); void gpu_redraw(void); int gsp_screen(int s, u32 *addr, u32 *stride, u32 *format); extern u32 g_frames;
void gpu_init(void); void gpu_show(u32 top, u32 bottom); void gpu_status(void); void gpu_times(void); void gpu_worked(u64 t);
void gpu_list(const u32 *words, u32 va, u32 bytes);
void gpu_fill(u32 from, u32 to, u32 value, u32 control);
void gpu_transfer(u32 in, u32 out, u32 in_dim, u32 out_dim, u32 flags);
void gpu_copy(u32 in, u32 out, u32 size, u32 in_dim, u32 out_dim);
#ifdef __cplusplus
}
#endif
