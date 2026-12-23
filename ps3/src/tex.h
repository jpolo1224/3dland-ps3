// The 3DS's textures as the RSX's A8R8G8B8, in its own order of texels, the bottom row first as the 3DS counts.
#pragma once
#include <stdint.h>
extern const uint8_t tex_bits[14];
void tex_decode(uint32_t *to, uint32_t va, int fmt, uint32_t w, uint32_t h);
