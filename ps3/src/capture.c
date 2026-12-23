// For the work on the renderer: everything one picture is made of, kept in a file (USRDIR/cap<n>.bin): the chip's state,
// the memory, and every command until two pictures later. tools/ reads it on the Mac.
#include "g3.h"
#include "pica.h"
#include <stdio.h>
// the toolkit's file calls exist only where they are inlined
#define inline __inline __attribute__((always_inline))
#define __inline__ __inline __attribute__((always_inline))
#include <ppu-lv2.h>
#include <lv2/sysfs.h>
#undef inline
#undef __inline__
#include <sys/systime.h>
int cap_want; static s32 f = -1; static u32 since, count;
static void put(const void *p, u32 n) { u64 w; for (const u8 *b = p; n;) { u32 k = n > 0x100000 ? 0x100000 : n; if (sysLv2FsWrite(f, b, k, &w) || w != k) { k_log("the capture can't be written"); break; } b += k; n -= k; } }
static void part(const char *tag, u32 arg, const void *p, u32 n) { u32 h[4] = { 0, arg, n, 0 }; memcpy(h, tag, 4); put(h, 16); put(p, n); }
static void memory(u32 a, u32 e) {
    for (; a < e;) { u32 z = a; while (a < e) { const u32 *p = P(a); int any = 0; for (int i = 0; i < 4096; i++) if (p[i]) { any = 1; break; } if (!any) break; a += 0x4000; } if (a > z) part("MEM ", z, P(z), a - z); else a += 0x4000; }
}
void cap_jump(u32 va, u32 bytes) { if (f >= 0) part("JUMP", va, P(va), bytes); }
void cap_command(const u32 *w, const u32 *list) {
    static u32 last; int fresh = g_frames != last; last = g_frames;
    if (f < 0 && cap_want && fresh && count < 12) {
        char n[80]; snprintf(n, sizeof n, "/dev_hdd0/game/SM3LPS301/USRDIR/cap%u.bin", count++); cap_want = 0;
        if (sysLv2FsOpen(n, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &f, 0666, 0, 0)) { f = -1; k_log("no capture at %s", n); return; }
        k_log("keeping a picture in %s", n); k_freeze(1); sysUsleep(20000); since = g_frames;
        part("PICA", 0, &pica, sizeof pica); memory(VA_LINEAR, VA_LINEAR + g_linear_size); memory(0x1F000000, 0x1F600000); k_freeze(0);
    }
    if (f < 0) return;
    if (g_frames - since >= 2) { part("END ", 0, w, 0); sysLv2FsClose(f); f = -1; k_log("kept"); return; }
    u32 s[6]; for (int i = 0; i < 2; i++) gsp_screen(i, s + 3 * i, s + 3 * i + 1, s + 3 * i + 2);
    part("SCRN", g_frames, s, sizeof s); part("CMD ", w[0], w, 32); if ((w[0] & 0xff) == 1) part("LIST", w[1], list ? list : P(w[1]), w[2]);
}
