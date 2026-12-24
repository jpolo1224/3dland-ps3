// What the PICA200 does to a pixel (textures, lighting, six combiners, fog, alpha test) as RSX fragment programs.
// Plain C, the same on the PS3 and in the checks on the Mac.
#pragma once
#include <stdint.h>
// numbers that change without the program changing: written into its code for each draw
enum { FPN_KONST = 0 /* 6 */, FPN_BUF = 6, FPN_FOG, FPN_ALPHA /* where it rounds up to the reference, where past it, the reference in steps of 1/255 */, FPN_DEPTH /* fog_place */, FPN_AMBIENT,
       FPN_ONE = 11 /* the scene's ambient light and the first light's */, FPN_LIGHT = 12 /* for each of 8: specular 0, specular 1, diffuse, ambient, position, spot direction, distance bias and scale, position at length 1 */, FPN_EACH = 8, FPN_COUNT = 12 + 64 };
typedef struct {
    uint32_t src[6], op[6], comb[6], scale[6];
    uint32_t buffer;        // 0x0E0: fog, what goes into the buffer, which way fog runs
    uint32_t alpha;         // 0x104 without its reference
    uint32_t tex;           // 0x080's units, bit 13 unit 2 uses coordinate 1; 16-21 borders
    uint32_t light;         // 1: on
    uint32_t c0, c1, n, ids, abs, in, lscale, cfg;
    uint32_t wbuffer;
} FpKey;
typedef struct { uint16_t word, id; } FpPatch;
#define FP_WORDS 16384
typedef struct { uint32_t w[FP_WORDS]; int n, regs, kill; FpPatch patch[1024]; int patches; uint32_t vary /* VPO_ bits it reads */; const char *why; } FpCode;
void fp_key(FpKey *k, const uint32_t *reg);
int fp_build(FpCode *o, const FpKey *k);
void fp_numbers(float n[FPN_COUNT][4], const uint32_t *reg);
// The tables, FP_TABLE_WIDTH x 32 texels of four 16-bit floats: from entry 0, from entry -128, both again the other way round; rows 0-23 light, 24 fog
#define FP_TABLE_WIDTH 264
void fp_tables(uint32_t *texels, const uint32_t light[24][256], const uint32_t fog[128]);
void fp_table(uint32_t *row, const uint32_t *light); void fp_fog(uint32_t *row, const uint32_t *fog);    // one row
void fp_show(FpCode *o);        // texture 0 through numbers 0-2 (rows), 3 and 4 times alpha added
void fp_paint(FpCode *o);       // texture 0 times number 0
void fp_copy(FpCode *o);        // texture 0 as it is
