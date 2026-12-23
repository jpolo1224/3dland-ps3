// The pictures ps3/src/capture.c keeps, read back on the Mac: the 3DS's memory as the 3DS has it (little-endian).
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
typedef struct { char tag[5]; uint32_t arg, size; uint32_t *w; } Part;
static uint8_t *cap_mem; static Part *caps; static int ncaps;
static void cap_open(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) { perror(path); exit(1); }
    cap_mem = mmap(0, 0x20000000, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0); uint32_t h[4];
    while (fread(h, 16, 1, f) == 1) {
        caps = realloc(caps, (ncaps + 1) * sizeof *caps); Part *p = &caps[ncaps++]; memcpy(p->tag, h, 4); p->tag[4] = 0; p->arg = __builtin_bswap32(h[1]); p->size = __builtin_bswap32(h[2]);
        p->w = malloc(p->size + 16); if (fread(p->w, 1, p->size, f) != p->size) { printf("%s is cut short at %s\n", path, p->tag); ncaps--; break; }
        for (uint32_t i = 0; i < p->size / 4; i++) p->w[i] = __builtin_bswap32(p->w[i]);
        if (!strcmp(p->tag, "MEM ")) { memcpy(cap_mem + p->arg, p->w, p->size); free(p->w); p->w = 0; }
    }
    fclose(f);
}
static void cap_png(const char *path, const uint8_t *rgb, int w, int h) {   // a .ppm, which everything here reads
    FILE *f = fopen(path, "wb"); fprintf(f, "P6 %d %d 255\n", w, h); fwrite(rgb, 3, (size_t)w * h, f); fclose(f);
}
