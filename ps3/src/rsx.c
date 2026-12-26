// The PS3's side of drawing: video mode, command buffer, flips and graphics memory. From the Sunshine port's ps3_rsx.cpp.
#include "g3.h"
#include "rsx.h"
#include <malloc.h>
#include <stdio.h>
#include <ppu-lv2.h>
#include <sys/systime.h>
#include <rsx/rsx.h>
#include <rsx/nv40.h>
#include <sysutil/video.h>
enum { SCREENS = 3, LIBRARY = 64 << 10, SEGMENTS = 4, SEGMENT = 512 << 10, SEGMENT_START = 1 << 20, HOST = 3 << 20, ROOM = 8192, RING = 10 << 20, LABEL = 255, SHOWN = 65 };
uint32_t *rsx_at, rsx_w, rsx_h, rsx_turn = 1, rsx_pitch /* of the screens */;
static gcmContextData *ctx; static u32 *segment[SEGMENTS], segment_at[SEGMENTS], segment_label[SEGMENTS], label = 1, back, colour[SCREENS], ring_at[2], used; static int now = SEGMENTS - 1, half; static u32 half_label[2], *kept;
static u8 *ring[2];
#define TOOLKIT(x) do { ctx->current = rsx_at; x; rsx_at = ctx->current; } while (0)
// What goes to graphics memory is on its way for a while, and the RSX must not be sent to read something that is not there
// yet. Reading a word back from there takes until all that was written before has arrived.
static volatile u32 *there;
static void flush(void) { if (there) { __asm__ volatile("sync"); (void)*there; __asm__ volatile("sync"); } rsxFlushBuffer(ctx); }
void rsx_aside(u32 *to) { kept = rsx_at; rsx_at = to; }
u32 *rsx_aside_end(void) { u32 *e = rsx_at; rsx_at = kept; kept = 0; return e; }
void rsx_submit(void) { if (!kept) TOOLKIT(flush()); }
static u32 put_label(void) { u32 *a = kept ? rsx_at : 0; if (a) rsx_at = kept; TOOLKIT(rsxSetWriteBackendLabel(ctx, LABEL, ++label); flush()); if (a) { kept = rsx_at; rsx_at = a; } return label; }
uint64_t rsx_waited, rsx_flip_waited;
static void wait_label(u32 v) { volatile u32 *l = (volatile u32 *)gcmGetLabelAddress(LABEL); if ((s32)(*l - v) >= 0) return; u64 t = k_tb(); while ((s32)(*l - v) < 0) sysUsleep(50); rsx_waited += k_tb() - t; }
void rsx_finish(void) { wait_label(put_label()); }
static void next_segment(int first) {
    int next = (now + 1) % SEGMENTS; if (!first) segment_label[now] = put_label();
    if (segment_label[next]) wait_label(segment_label[next]);
    if (!first) ctx->current = rsx_at;
    rsxSetJumpCommand(ctx, segment_at[next]);
    ctx->begin = ctx->current = segment[next]; ctx->end = segment[next] + SEGMENT / 4 - 4; now = next; rsx_at = segment[next]; flush();
}
void rsx_room(void) { if (!kept && segment[now] + SEGMENT / 4 - 4 - rsx_at < ROOM) next_segment(0); }
static int set_mode(u32 lines) {
    static const u32 modes[] = { VIDEO_RESOLUTION_1080, VIDEO_RESOLUTION_720, VIDEO_RESOLUTION_480, VIDEO_RESOLUTION_576, VIDEO_RESOLUTION_1080 };      // 1080 last too: some have nothing else
    for (int i = lines >= 1080 ? 0 : 1; i < 5; i++) {
        videoResolution r; if (videoGetResolutionAvailability(VIDEO_PRIMARY, modes[i], VIDEO_ASPECT_AUTO, 0) != 1 || videoGetResolution(modes[i], &r)) continue;
        videoConfiguration c; memset(&c, 0, sizeof c); c.resolution = modes[i]; c.format = VIDEO_BUFFER_FORMAT_XRGB; c.aspect = VIDEO_ASPECT_AUTO; c.pitch = gcmGetTiledPitchSize(r.width * 4);     // as rsx_mode's screens are
        if (videoConfigure(VIDEO_PRIMARY, &c, NULL, 0)) continue;
        rsx_w = r.width; rsx_h = r.height; return 1;
    }
    return 0;
}
void *rsx_alloc(u32 bytes, u32 *offset) { void *p = rsxMemalign(128, (bytes + 127) & ~127u); if (p) { u32 o; rsxAddressToOffset(p, &o); *offset = o; } return p; }
// What is drawn into lies in tiles: the pixels of a small square next to each other in memory. In rows, as it is otherwise, a
// PS3 draws at about half the speed. There are 15 such regions, and they are only changed while the RSX has nothing to do.
enum { REGIONS = 15, TILE = 64 << 10 };
static struct { void *p; } region[REGIONS]; static int no_tiles = -1;
u32 rsx_tiled_pitch(u32 pitch) { return gcmGetTiledPitchSize(pitch); }
void *rsx_alloc_tiled(u32 pitch, u32 rows, int depth, u32 *offset) {        // pitch: one of the above; 0: not to be had
    if (no_tiles < 0) { FILE *f = fopen("/dev_hdd0/game/SM3LPS301/USRDIR/debug/no_tiles.txt", "r"); no_tiles = f != 0; if (f) fclose(f); }
    int i = 0; while (i < REGIONS && region[i].p) i++; if (no_tiles || i == REGIONS || !pitch || gcmGetTiledPitchSize(pitch) != pitch) return 0;
    u32 bytes = (pitch * ((rows + 63) & ~63u) + TILE - 1) & ~(TILE - 1), o = 0; void *p = rsxMemalign(TILE, bytes); if (!p) return 0;
    rsxAddressToOffset(p, &o); if (o & (TILE - 1)) { rsxFree(p); return 0; }
    rsx_finish(); s32 r = gcmSetTileInfo(i, GCM_LOCATION_RSX, o, bytes, pitch, GCM_COMPMODE_DISABLED, 0, depth ? 2 : 0); if (!r) r = gcmBindTile(i);
    if (r) { k_log("no tiles for %u x %u rows: %08x", pitch, rows, r); rsxFree(p); return 0; }
    region[i].p = p; *offset = o; return p;
}
void rsx_free(void *p) { if (p) for (int i = 0; i < REGIONS; i++) if (region[i].p == p) { rsx_finish(); gcmUnbindTile(i); region[i].p = 0; } rsxFree(p); }
// Colour programs with their numbers in them. Each is written once and stays where it is, as most are the same in every
// picture. The blocks are filled in turn. The one after the block being filled is given up early, and used again only when
// that is some pictures ago: draws that were kept for the picture between two others may still name what is in it.
enum { BLOCKS = 8, BLOCK = 256 << 10, AGO = 5 };
static u8 *programs; static u32 programs_at, block, block_used, block_turn[BLOCKS] = { 1, 1, 1, 1, 1, 1, 1, 1 }, given_up, pictures;
u32 rsx_programs;
int rsx_program_kept(const Place *p) { return p->turn && p->turn == block_turn[p->block]; }
void *rsx_program(u32 bytes, Place *place) {
    bytes = (bytes + 127) & ~127u; if (!programs || bytes > BLOCK) return 0;
    if (block_used + bytes > BLOCK) {
        if (pictures - given_up < AGO) return 0;
        block = (block + 1) % BLOCKS; block_used = 0; block_turn[(block + 1) % BLOCKS]++; given_up = pictures;
        rsx_reg(NV40TCL_TEX_CACHE_CTL, 1);      // the RSX may remember what was here
    }
    u32 at = block * BLOCK + block_used; place->offset = programs_at + at; place->block = block; place->turn = block_turn[block];
    block_used += bytes; rsx_programs++; return programs + at;
}
int rsx_open(void) {                             // once: the screen that copies the game over opens it before the game does
    static int open; if (open) return 1;
    void *host = memalign(1 << 20, HOST); if (!host) return 0;
    rsxInit(&ctx, LIBRARY, HOST, host); if (!ctx) return 0;
    for (int i = 0; i < SEGMENTS; i++) { segment[i] = (u32 *)((u8 *)host + SEGMENT_START + i * SEGMENT); u32 o; rsxAddressToOffset(segment[i], &o); segment_at[i] = o; }
    next_segment(1);
    for (int i = 0; i < 2; i++) if (!(ring[i] = rsx_alloc(RING, &ring_at[i]))) return 0;
    programs = rsx_alloc(BLOCKS * BLOCK, &programs_at); there = (volatile u32 *)ring[0];
    return open = rsx_mode(720);
}
// Which picture the television gets. A finished one waits here for the next refresh, and drawing goes on in another buffer
// at once: with the chip itself waiting for the refresh, a picture that came a little late cost a whole one more.
static void *screen[SCREENS]; static int nscreens; static volatile u32 busy[SCREENS], on_screen, flipping, flip_to, queue[8], shown, flips; static volatile u32 *finished; static u32 queued; static int have_back, stuck, handlers;
static volatile struct { u32 at, kind, a, b; } seen[256]; static volatile u32 nseen;   // for debug/flips.txt
static void saw(u32 kind, u32 a, u32 b) { u32 i = __sync_fetch_and_add(&nseen, 1) & 255; seen[i].at = (u32)k_us(); seen[i].kind = kind; seen[i].a = a; seen[i].b = b; }
static volatile u32 wrong, refreshes, told_late;
void rsx_tell(void) {
    static u32 r0, f0; k_log("screen: %u refreshes, %u pictures shown, %u drawn over, %u flips not told of", refreshes - r0, flips - f0, wrong, told_late); r0 = refreshes; f0 = flips;
    static int on = -1, left = 3; if (on < 0) { FILE *f = fopen("/dev_hdd0/game/SM3LPS301/USRDIR/debug/flips.txt", "r"); on = f != 0; if (f) fclose(f); } if (!on || !left) return; left--;
    u32 n = nseen; for (u32 i = n > 120 ? n - 120 : 0; i < n; i++) k_log("%u %s %u %u", seen[i & 255].at, seen[i & 255].kind == 0 ? "queued: id, buffer" : seen[i & 255].kind == 1 ? "asked: id, buffer" : "flipped: buffer, on screen", seen[i & 255].a, seen[i & 255].b);
}
// A console tells of a refresh first and of the flip it brought just after: with a flip only ever asked for at a refresh, every
// second refresh went by without one. So the flip that is done asks for the next one, if a refresh came since it was asked for.
// busy counts how often a buffer is waiting or on the screen: one that had to be used again too early is in there twice.
static volatile u32 asked_at; static volatile int late_done; static int late_flips;   // debug/console_flips.txt: told of in a console's order
static void next_flip(void) {
    if (!finished || flipping || shown == queued || (s32)(*finished - shown) <= 0) return;
    u32 q = queue[(shown + 1) & 7]; if (gcmSetFlipImmediate(q & 7)) return;
    flip_to = q >> 8; flipping = 1; asked_at = refreshes; shown++; saw(1, q & 7, flip_to);
}
static void flip_done(void) {
    if (!flipping) return; u32 was = on_screen; on_screen = flip_to; if (busy[was]) __sync_fetch_and_sub(&busy[was], 1); flipping = 0; flips++; u8 real = 99; gcmGetCurrentDisplayBufferId(&real); saw(2, flip_to, real);
    if (refreshes != asked_at) next_flip();
}
static int lost_flips;         // debug/lost_flips.txt: for ten seconds of every twenty they are not told of
static void on_flip(const u32 head) { (void)head; if (lost_flips && refreshes / 600 & 1) return; if (late_flips) late_done = 1; else flip_done(); }
// While the system shows something of its own over the game (a message, the PS button's menu), the word of a flip can get lost.
// A flip takes one refresh. So when it was asked for two or more ago, the screen itself is asked, and after five it is taken for
// done: waiting for longer, all buffers were soon in use, and pictures were drawn into the ones on the screen, dark and flickering.
static void on_refresh(const u32 head) {
    (void)head; refreshes++; u32 ago = refreshes - asked_at;
    if (flipping && !late_done && ago >= 2) { u8 id = 99; if (ago >= 5 || (!gcmGetCurrentDisplayBufferId(&id) && id == flip_to)) { told_late++; flip_done(); } }
    next_flip(); if (late_done) { late_done = 0; flip_done(); }
}
static int free_screen(void) { for (int i = 1; i <= nscreens; i++) { int b = (back + i) % nscreens; if (!busy[b]) return b; } return -1; }
static void need_back(void) {                    // the console's own menu can keep the picture for itself: nothing waits for that twice
    if (have_back) return; int b = free_screen(); u32 f = flips;
    if (b < 0) { u64 t = k_tb(); for (int i = 0; (b = free_screen()) < 0 && i < (stuck ? 170 : 2500); i++) sysUsleep(100); rsx_flip_waited += k_tb() - t; if (flips != f) stuck = 0; }
    if (b < 0) { stuck = 1; b = (on_screen + 1) % nscreens; if (b == (int)flip_to) b = (b + 1) % nscreens; }
    back = b; have_back = 1;
}
static void all_shown(void) { for (int i = 0; i < 2500 && (shown != queued || flipping); i++) sysUsleep(100); }
int rsx_mode(u32 lines) {
    u32 w = rsx_w, h = rsx_h, at[SCREENS], n; void *p[SCREENS]; if (w) { rsx_finish(); all_shown(); }
    if (!set_mode(lines)) return 0;
    if (rsx_w == w && rsx_h == h) return 1;
    n = SCREENS;          // at 1080 lines too: with two, a console shows only every second refresh
    u32 pitch = gcmGetTiledPitchSize(rsx_w * 4);       // 1080 lines need rows a little longer than they are
    for (u32 i = 0; i < n; i++) { p[i] = rsx_alloc_tiled(pitch, rsx_h, 0, &at[i]); if (!p[i]) p[i] = rsx_alloc(pitch * ((rsx_h + 63) & ~63), &at[i]); if (!p[i] && i >= 2) { n = i; break; } if (!p[i]) { if (i) rsx_free(p[0]); if (w) set_mode(h); rsx_w = w; rsx_h = h; return 0; } memset(p[i], 0, pitch * rsx_h); }
    rsx_pitch = pitch;
    finished = 0;                  // the handlers do nothing meanwhile
    for (u32 i = 0; i < SCREENS; i++) { if (i < n) gcmSetDisplayBuffer(i, at[i], pitch, rsx_w, rsx_h); if (screen[i]) rsx_free(screen[i]); screen[i] = i < n ? p[i] : 0; colour[i] = i < n ? at[i] : 0; busy[i] = !i; }
    gcmSetFlipMode(GCM_FLIP_VSYNC); nscreens = n; on_screen = flip_to = back = 0; have_back = stuck = flipping = 0; { volatile u32 *l = (volatile u32 *)gcmGetLabelAddress(SHOWN); *l = shown = queued; finished = l; }
    gcmResetFlipStatus(); if (!handlers) { FILE *f = fopen("/dev_hdd0/game/SM3LPS301/USRDIR/debug/console_flips.txt", "r"); if (f) { late_flips = 1; fclose(f); k_log("flips are told of late, as asked"); } { FILE *f2 = fopen("/dev_hdd0/game/SM3LPS301/USRDIR/debug/lost_flips.txt", "r"); if (f2) { lost_flips = 1; fclose(f2); k_log("half of the flips are not told of, as asked"); } } gcmSetFlipHandler(on_flip); gcmSetVBlankHandler(on_refresh); handlers = 1; } { int t = 0; for (int i = 0; i < REGIONS; i++) t += region[i].p != 0; k_log("the screen is %u x %u, %u buffers, %d in tiles", rsx_w, rsx_h, n, t); } return 1;
}
// Written out here, as librsx's own does not write into memory of ours (rsx_aside)
void rsx_target(u32 c, u32 pitch, u32 d, u32 dpitch, u32 w, u32 h, int samples) {
    rsx_reg(NV40TCL_DMA_COLOR0, 0xFEED0000); rsx_reg(NV40TCL_DMA_COLOR1, 0xFEED0000); rsx_cmd(NV40TCL_DMA_COLOR2, 2); rsx_word(0xFEED0000); rsx_word(0xFEED0000); rsx_reg(NV40TCL_DMA_ZETA, 0xFEED0000);
    rsx_cmd(NV40TCL_RT_FORMAT, 6); rsx_word((31 - __builtin_clz(h)) << 24 | (31 - __builtin_clz(w)) << 16 | (samples == 4 ? GCM_SURFACE_SQUARE_ROTATED_4 : samples == 2 ? GCM_SURFACE_DIAGONAL_CENTERED_2 : GCM_SURFACE_CENTER_1) << 12 | GCM_SURFACE_TYPE_LINEAR << 8 | GCM_SURFACE_ZETA_Z24S8 << 5 | GCM_SURFACE_A8R8G8B8);
    rsx_word(pitch); rsx_word(c); rsx_word(d); rsx_word(0); rsx_word(64); rsx_reg(NV40TCL_ZETA_PITCH, dpitch);
    rsx_cmd(NV40TCL_COLOR2_PITCH, 4); rsx_word(64); rsx_word(64); rsx_word(0); rsx_word(0); rsx_reg(NV40TCL_RT_ENABLE, GCM_SURFACE_TARGET_0); rsx_reg(NV40TCL_WINDOW_OFFSET, 0);
    rsx_cmd(NV40TCL_RT_HORIZ, 2); rsx_word(w << 16); rsx_word(h << 16); rsx_reg(NV40TCL_SHADER_WINDOW, 1 << 12 | h);
}
u32 rsx_back(void) { need_back(); return colour[back]; }
int rsx_flipping(void) { return !have_back && free_screen() < 0; }   // no buffer is free
void rsx_show(void) {
    need_back(); s32 id = -1; for (int i = 0; i < 2500; i++) { TOOLKIT(id = (s32)gcmSetPrepareFlip(ctx, back)); if (id >= 0 && id < 8) break; if (stuck) break; sysUsleep(100); }
    if (id < 0 || id > 7) { rsx_submit(); have_back = 0; return; }      // no room among those that wait: this one is not shown
    saw(0, id, back); if (busy[back]) wrong++; __sync_fetch_and_add(&busy[back], 1); queue[(queued + 1) & 7] = back << 8 | id; __asm__ volatile("lwsync" : : : "memory"); queued++;
    TOOLKIT(rsxSetWriteBackendLabel(ctx, SHOWN, queued); flush()); have_back = 0;
}
// The chip remembers vertices by where they were and does not notice that others have been put there since: it has to be told
// whenever the ring starts over. An emulator reads them anew each time; a PS3 draws with the old ones. In the order of Sony's own library.
static void new_vertices(void) { rsx_reg(NV40TCL_VTX_CACHE_INVALIDATE2, 0); for (int i = 0; i < 3; i++) rsx_reg(NV40TCL_VTX_CACHE_INVALIDATE, 0); }
void rsx_next(void) { half_label[half] = put_label(); half ^= 1; if (half_label[half]) wait_label(half_label[half]); used = 0; rsx_turn++; pictures++; rsx_room(); new_vertices(); }
int rsx_fits(u32 bytes) { return used + bytes <= RING; }
void rsx_reserve(u32 bytes) { if (bytes > RING) k_fatal("a draw of %u bytes", bytes); if (used + bytes > RING) { rsx_finish(); used = 0; rsx_turn++; new_vertices(); } }
void *rsx_ring(u32 bytes, u32 *offset) { void *p = ring[half] + used; *offset = ring_at[half] + used; used += (bytes + 127) & ~127u; return p; }
