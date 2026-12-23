// PICA200 vertex programs as RSX vertex programs. Plain C, the same on the PS3 and in the checks on the Mac.
#pragma once
#include <stdint.h>
// RSX constants: 0-95 the program's own; then VPC_FIX .. four rows that take the 3DS's clip space to the target
enum { VPC_K = 96 /* 0 1 0.5 -1 */, VPC_FIX = 97, VPC_INT = 101 /* aL's start, unused */, VPC_COUNT = 102 };
// RSX outputs, by texture coordinate: 0 uv0 uv1, 1 uv2 and w, 2 quaternion, 3 view; the colour is COL0
enum { VPO_UV01 = 1, VPO_UV2 = 2, VPO_QUAT = 4, VPO_VIEW = 8, VPO_COL = 16 };
#define VP_MAX 512
typedef struct {
    uint32_t w[VP_MAX][4]; int n;       // the instructions
    uint32_t inputs, outputs;           // the RSX's masks of attributes and results
    const char *why;                    // 0, or what it could not do
} VpCode;
// outputs wanted: VPO_ bits
int vp_build(VpCode *o, const uint32_t *prog, const uint32_t *swz, const uint32_t *reg, uint32_t want);
