// The main program: starts the next small one, or shows the results.
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <ppu-lv2.h>
#include <rsx/rsx.h>
#include <rsx/nv40.h>
#include <sys/process.h>
#include <sysutil/msg.h>
#include <sysutil/sysutil.h>
#include "../ps3/src/g3.h"
#include "../ps3/src/rsx.h"
#include "probe.h"
SYS_PROCESS_PARAM(1001, 0x100000)
enum { TESTS = 16, NOT_YET = 0, OK, REFUSED, CRASHED, MEMORY };
static int result[TESTS + 1], last, state; static char text[512];
void k_log(const char *f, ...) { (void)f; }
void k_fatal(const char *f, ...) { (void)f; sysProcessExit(1); for (;;) ; }
static void event(u64 status, u64 param, void *p) { (void)param; (void)p; if (status == SYSUTIL_EXIT_GAME) sysProcessExit(0); }
static void show(void) { rsx_room(); rsx_target(rsx_back(), rsx_w * 4, rsx_back(), rsx_w * 4, rsx_w, rsx_h, 1); rsx_cmd(NV40TCL_SCISSOR_HORIZ, 2); rsx_word(rsx_w << 16); rsx_word(rsx_h << 16); rsx_reg(NV40TCL_COLOR_MASK, 0x01010101); rsx_reg(NV40TCL_CLEAR_VALUE_COLOR, 0); rsx_reg(NV40TCL_CLEAR_BUFFERS, 0xF0); rsx_show(); sysUtilCheckCallback(); }
static volatile int answer; static void answered(msgButton b, void *p) { (void)b; (void)p; answer = 1; }
static void say(const char *t) {
    static int up; if (!up) { if (!rsx_open()) return; sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, event, 0); up = 1; }
    answer = 0; show(); if (msgDialogOpen2(MSG_DIALOG_NORMAL | MSG_DIALOG_BTN_TYPE_OK, t, answered, 0, 0)) return;
    while (!answer) show(); for (int i = 0; i < 20; i++) show();
}
static void read_log(void) {
    char w[16]; int n; FILE *f = fopen(LOG, "rb"); if (!f) return;
    while (fscanf(f, "%15s %d", w, &n) == 2) {
        if (n < 1 || n > TESTS) continue;
        if (!strcmp(w, "try")) last = n, state = REFUSED; else if (!strcmp(w, "start")) state = CRASHED; else { result[n] = !strcmp(w, "ok") ? OK : !strcmp(w, "memory") ? MEMORY : !strcmp(w, "refused") ? REFUSED : CRASHED; last = 0; }
    }
    fclose(f);
}
static u32 addresses(u32 size, u32 pages, u32 align) { u32 at = 0; lv2syscall4(330, size, pages | 0xF, align, (u64)(uintptr_t)&at); return (s32)p1 ? (u32)p1 : at; }
static u32 memory(u32 size, u32 pages) { u32 at = 0; lv2syscall3(348, size, pages, (u64)(uintptr_t)&at); return (s32)p1 ? (u32)p1 : at; }
int main(void) {
    read_log(); int fresh = 1; for (int i = 1; i <= TESTS; i++) if (result[i]) fresh = 0;
    // the last one was started and never came back
    if (last) { result[last] = state; note(state == REFUSED ? "refused" : "crashed", last); fresh = 0; }
    if (fresh) say("This tests which kinds of programs your PS3 can start. It takes a minute or two.\n\nThe screen will flash a few times. If you land on the XMB with an error, that is part of the test: just start this again, until you see \"All done\".");
    // 1 and 2 are the same program, signed in two ways: the rest use the way that works
    int way = result[1] == OK ? 'A' : result[2] == OK ? 'N' : 0;
    for (int i = 1; i <= TESTS; i++) {
        if (result[i] || (i == 2 && way == 'A')) continue; if (i > 2 && !way) break;
        char p[96]; snprintf(p, sizeof p, DIR "T%02d%c.SELF", i, i == 1 ? 'A' : i == 2 ? 'N' : way); note("try", i);
        sysProcessExitSpawn2(p, 0, 0, 0, 0, 1001, SYS_PROCESS_SPAWN_STACK_SIZE_1M);
    }
    static const char *names[] = { "-", "ok", "NO", "CRASH", "MEM" }; int n = snprintf(text, sizeof text, "All done. Please send a photo of this.\n\n");
    for (int i = 1; i <= TESTS; i++) n += snprintf(text + n, sizeof text - n, "%d %s%s", i, names[result[i]], i % 8 ? "   " : "\n");
    n += snprintf(text + n, sizeof text - n, "\n%08x  %08x  %08x", addresses(0x10000000, 0x200, 0x10000000), addresses(0x10000000, 0x400, 0x10000000), addresses(0x20000000, 0x400, 0x80000000u));
    n += snprintf(text + n, sizeof text - n, "\n%08x  %08x", memory(0x100000, 0x200), memory(0x3C00000, 0x400));
    FILE *f = fopen(DIR "summary.txt", "wb"); if (f) { fputs(text, f); fclose(f); }
    say(text); return 0;
}
