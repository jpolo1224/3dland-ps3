// Super Mario 3D Land on the PS3: the game file is found, its program put in memory, and the game started.
#include "g3.h"
#include "setup.h"
#include "settings.h"
#include "menu.h"
#include "mods.h"
#include <sys/process.h>
#include <sys/systime.h>
#include <sysutil/sysutil.h>
#include <sysmodule/sysmodule.h>
SYS_PROCESS_PARAM(1001, 0x100000)
extern u32 game_functions[]; extern const u32 game_function_count; extern char game_code_start[];
u32 g_linear_size = 0x03C00000;
void gsp_status(void); void rsx_tell(void);
static volatile int quit;
static void on_system(u64 status, u64 param, void *p) { (void)param; (void)p; if (status == SYSUTIL_EXIT_GAME) quit = 1; }
u32 host_of(u32 pc) {
    if (pc < VA_IMAGE || pc >= 0x3A2000u || pc & 3) return 0;
    u32 h = *(u32 *)P(pc); if (h < game_functions[0] || h > game_functions[2 * (game_function_count - 1)] || h & 3) return 0;
    return *(u32 *)H(h - 4) == pc ? h : 0;
}
int main(void) {
    int there = memory_open(); if (there) k_init();
    sysModuleLoad(SYSMODULE_FS); k_log_open(); k_log("Super Mario 3D Land for PS3");
    sysModuleLoad(SYSMODULE_IO); sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, on_system, 0);
    if (!there) { setup_say("The PS3 did not give the game its memory. Restart the console and try again."); return 1; }
    settings_load(); if (!setup_files()) return 0;
    if (fs_open_game("/dev_hdd0/game/SM3LPS301/USRDIR/game.cci")) return 1;
    int prio = fs_load_code(); if (prio < 0) return 1; mods_start();
    // where a function starts, the game's memory now names its translation (see glue.S)
    for (u32 i = 0; i < game_function_count; i++) { u32 h = game_functions[2 * i]; *(u32 *)P(*(u32 *)H(h - 4)) = h; }
    k_log("%u functions; starting", game_function_count);
    k_run_main(VA_IMAGE, prio);
    u64 next = k_us(), told = next;
    while (!quit && !game_ends) {
        next += 16667; u64 now = k_us(); while (next > now) { sysUsleep(next - now > 1000 ? 1000 : next - now); now = k_us(); if (now < next && !menu_open && gsp_late()) next = now; } if (now - next > 100000) next = now;
        input_update(); if (menu_open) gsp_redraw(); else gsp_vblank(); sysUtilCheckCallback();
        if (now - told >= 1000000) { told = now; menu_second(); static int n; if (++n % 10 == 0) { gpu_times(); rsx_tell(); } if (n == 60) { n = 0; gpu_status(); } }
    }
    k_log("closed"); if (game_ends == 2) sysProcessExitSpawn2("/dev_hdd0/game/SM3LPS301/USRDIR/EBOOT.BIN", 0, 0, 0, 0, 1001, SYS_PROCESS_SPAWN_STACK_SIZE_1M);
    sysProcessExit(0); return 0;
}
