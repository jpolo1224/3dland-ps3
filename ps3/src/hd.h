// HD textures: a pack in the format the 3DS emulators read (tex1_<w>x<h>_<hash>_<format>.png, zipped, "use_new_hash"), made
// into the RSX's compressed textures on the console and kept for the next time.
#pragma once
#include <stdint.h>
typedef struct { uint32_t offset, w, h, levels; } HdView;
int hd_open(const char *dir);                                   // <dir>/*.zip; how many pictures there are
uint64_t hd_hash(uint32_t va, uint32_t bytes);                  // a texture of the game's, as packs name it
int hd_look(uint64_t hash, uint32_t w, uint32_t h, uint32_t fmt);
// a picture as DXT5 with its smaller sizes; w, h: what it stands for. malloc'd, 0 if it cannot be used
uint8_t *hd_make(int id, uint32_t *w, uint32_t *h, uint32_t *levels, uint32_t *bytes);
// ---- by the graphics thread
void hd_start(void); int hd_have(void); void hd_status(void);
int hd_find(uint32_t va, uint32_t bytes, uint32_t w, uint32_t h, uint32_t fmt);     // -1: none
int hd_view(int id, HdView *v);                                 // 0: not there yet, and asked for
int hd_drop(void);                                              // graphics memory is needed
void hd_tick(uint32_t frame);
