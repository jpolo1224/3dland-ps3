// One of the small programs. Its layout and the memory it asks for come from probe/make.py.
#include <stdint.h>
#include <sys/process.h>
#include "probe.h"
extern const uint32_t layout[];                 // its number, how many blocks, and address and size of each
int main(void) {
    int n = layout[0], good = 1; note("start", n);
    for (uint32_t i = 0; i < layout[1]; i++) {
        volatile uint32_t *a = (volatile uint32_t *)(uintptr_t)layout[2 + 2 * i], *b = a + layout[3 + 2 * i] / 4 - 1;
        if (*a || *b) good = 0;
        *a = 0x12345678 + i; *b = ~i; if (*a != 0x12345678 + i || *b != ~i) good = 0;
    }
    note(good ? "ok" : "memory", n);
    sysProcessExitSpawn2(DIR "EBOOT.BIN", 0, 0, 0, 0, 1001, SYS_PROCESS_SPAWN_STACK_SIZE_1M); return 0;
}
