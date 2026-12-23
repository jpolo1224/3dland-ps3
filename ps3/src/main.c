// Super Mario 3D Land on the PS3: the game file is found, its program put in memory, and the game started.
#include "g3.h"
#include <sys/process.h>
#include <sys/systime.h>
#include <sysutil/sysutil.h>
#include <sysmodule/sysmodule.h>
SYS_PROCESS_PARAM(1001, 0x40000)
extern u32 game_functions[]; extern const u32 game_function_count; extern char game_code_start[];
u32 g_linear_size = 0x03C00000;
void gsp_status(void);
static volatile int quit;
static void on_system(u64 status, u64 param, void *p) { (void)param; (void)p; if (status == SYSUTIL_EXIT_GAME) quit = 1; }
u32 host_of(u32 pc) {
    if (pc < VA_IMAGE || pc >= 0x3A2000u || pc & 3) return 0;
    u32 h = *(u32 *)P(pc); if (h < game_functions[0] || h > game_functions[2 * (game_function_count - 1)] || h & 3) return 0;
    return *(u32 *)P(h - 4) == pc ? h : 0;
}
int main(void) {
    k_init(); k_log("Super Mario 3D Land for PS3");
    sysModuleLoad(SYSMODULE_FS); sysModuleLoad(SYSMODULE_IO); sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, on_system, 0);
    if (fs_open_game("/dev_hdd0/game/SM3LPS301/USRDIR/game.cci")) return 1;
    int prio = fs_load_code(); if (prio < 0) return 1;
    // where a function starts, the game's memory now names its translation (see glue.S)
    for (u32 i = 0; i < game_function_count; i++) { u32 h = game_functions[2 * i]; *(u32 *)P(*(u32 *)P(h - 4)) = h; }
    k_log("%u functions; starting", game_function_count);
    k_run_main(VA_IMAGE, prio);
    u64 next = k_us(), told = next;
    while (!quit) {
        next += 16667; u64 now = k_us(); if (next > now) sysUsleep(next - now); else if (now - next > 100000) next = now;
        { static const u8 at[] = { 12, 35, 60, 90, 120 }; static u32 n; if (n < sizeof at && now > at[n] * 1000000ull) { n++; cap_want = 1; } }   // for now: some pictures by themselves
        input_update(); gsp_vblank(); sysUtilCheckCallback();
        if (now - told > 5000000) { told = now; gsp_status(); gpu_status(); k_report(); }
    }
    k_log("closed"); sysProcessExit(0); return 0;
}
