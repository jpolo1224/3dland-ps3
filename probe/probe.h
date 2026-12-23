// Which program layouts does a PS3 start? The main program starts the small ones in turn; one that starts writes that down.
#pragma once
#include <stdio.h>
#define DIR "/dev_hdd0/game/LAYOUT001/USRDIR/"
#define LOG DIR "results.txt"
static inline void note(const char *what, int n) { FILE *f = fopen(LOG, "ab"); if (f) { fprintf(f, "%s %d\n", what, n); fclose(f); } }
