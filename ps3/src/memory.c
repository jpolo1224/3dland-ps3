// The 3DS's memory. A PS3 program's own file only gets memory where the PS3 puts programs, so this is asked for while it runs:
// 512 MB of addresses from 0x80000000, with memory only where the 3DS has some.
#include "g3.h"
#include <ppu-lv2.h>
static int place(u32 at, u32 size) {
    u32 id = 0; { lv2syscall4(332, 0xFFFF000000000000ull, size, 0x400, (u64)(uintptr_t)&id); if ((s32)p1) { k_log("no memory for %08x (%u MB): %x", at, size >> 20, (u32)p1); return 0; } }
    { lv2syscall3(334, (u64)(uintptr_t)P(at), id, 0x40000); if ((s32)p1) { k_log("the memory for %08x can't be placed: %x", at, (u32)p1); return 0; } }
    memset(P(at), 0, size); return 1;
}
int memory_open(void) {
    u32 got = 0; lv2syscall4(330, 0x20000000, 0x400 | 0xF, 0x80000000u, (u64)(uintptr_t)&got);
    if ((s32)p1 || got != 0x80000000u) { k_log("no addresses at 80000000: %x, got %08x", (u32)p1, got); return 0; }
    // the program; its stack and the blocks it shares with the services; the heap; the pictures' memory; the system's
    return place(VA_IMAGE, 0x400000) && place(VA_STACK_TOP - 0x100000, 0x200000) && place(VA_LINEAR, g_linear_size) && place(VA_VRAM, VA_VRAM_END - VA_VRAM) && place(VA_DSPRAM, 0x100000);
}
