// Four numbers at a time, on the PS3's vector unit and on the Mac. What a comparison comes to (any) is known without going by
// way of memory: that is what makes single floats slow on a PS3.
#pragma once
#include <stdint.h>
typedef float V4 __attribute__((vector_size(16), may_alias)); typedef int32_t I4 __attribute__((vector_size(16), may_alias)); typedef uint8_t B16 __attribute__((vector_size(16), may_alias));
#define ALL(x) (V4){ x, x, x, x }
#ifdef __PPU__
#include <altivec.h>
#include <malloc.h>
static inline int any(I4 m) { const __vector unsigned int none = { 0, 0, 0, 0 }; return vec_any_ne((__vector unsigned int)m, none); }
#define TURN(v, by) ((V4)vec_sld((__vector unsigned char)(v), (__vector unsigned char)(v), by))
#define LANE(v, n) ((V4)vec_splat((__vector float)(v), n))
#define MIX(v, how) ((V4)vec_perm((__vector unsigned char)(v), (__vector unsigned char)(v), (__vector unsigned char)(how)))
#define FLOOR(v) ((V4)vec_floor((__vector float)(v)))
#else
#include <arm_neon.h>
#define memalign(by, size) aligned_alloc(by, ((size) + (by) - 1) / (by) * (by))
static inline int any(I4 m) { return (m[0] | m[1] | m[2] | m[3]) != 0; }
#define TURN(v, by) __builtin_shufflevector(v, v, (by) / 4, (by) / 4 + 1, ((by) / 4 + 2) & 3, ((by) / 4 + 3) & 3)
#define LANE(v, n) __builtin_shufflevector(v, v, n, n, n, n)
#define MIX(v, how) ((V4)vqtbl1q_u8((uint8x16_t)(v), (uint8x16_t)(how)))
#define FLOOR(v) ((V4)vrndmq_f32((float32x4_t)(v)))
#endif
static inline V4 pick(I4 m, V4 a, V4 b) { return (V4)(((I4)a & m) | ((I4)b & ~m)); }     // a where m is set
