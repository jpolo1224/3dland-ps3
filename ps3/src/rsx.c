// The PS3's side of drawing: video mode, command buffer, flips and graphics memory. From the Sunshine port's ps3_rsx.cpp.
#include "g3.h"
#include "rsx.h"
#include <malloc.h>
#include <ppu-lv2.h>
#include <sys/systime.h>
#include <rsx/rsx.h>
#include <sysutil/video.h>
enum { LIBRARY = 64 << 10, SEGMENTS = 4, SEGMENT = 512 << 10, SEGMENT_START = 1 << 20, HOST = 3 << 20, ROOM = 8192, RING = 12 << 20, LABEL = 255 };
uint32_t *rsx_at, rsx_w, rsx_h, rsx_turn = 1;
static gcmContextData *ctx; static u32 *segment[SEGMENTS], segment_at[SEGMENTS], segment_label[SEGMENTS], label = 1, frame_label[2], back, colour[2], ring_at[2], used; static int now = SEGMENTS - 1, flipping;
static u8 *ring[2];
#define TOOLKIT(x) do { ctx->current = rsx_at; x; rsx_at = ctx->current; } while (0)
void rsx_submit(void) { TOOLKIT(rsxFlushBuffer(ctx)); }
static u32 put_label(void) { TOOLKIT(rsxSetWriteBackendLabel(ctx, LABEL, ++label); rsxFlushBuffer(ctx)); return label; }
static void wait_label(u32 v) { volatile u32 *l = (volatile u32 *)gcmGetLabelAddress(LABEL); while ((s32)(*l - v) < 0) sysUsleep(50); }
void rsx_finish(void) { wait_label(put_label()); }
static void next_segment(int first) {
    int next = (now + 1) % SEGMENTS; if (!first) segment_label[now] = put_label();
    if (segment_label[next]) wait_label(segment_label[next]);
    if (!first) ctx->current = rsx_at;
    rsxSetJumpCommand(ctx, segment_at[next]);
    ctx->begin = ctx->current = segment[next]; ctx->end = segment[next] + SEGMENT / 4 - 4; now = next; rsx_at = segment[next]; rsxFlushBuffer(ctx);
}
void rsx_room(void) { if (segment[now] + SEGMENT / 4 - 4 - rsx_at < ROOM) next_segment(0); }
static int set_mode(void) {
    static const u32 modes[] = { VIDEO_RESOLUTION_720, VIDEO_RESOLUTION_480, VIDEO_RESOLUTION_576, VIDEO_RESOLUTION_1080 };
    for (int i = 0; i < 4; i++) {
        videoResolution r; if (videoGetResolutionAvailability(VIDEO_PRIMARY, modes[i], VIDEO_ASPECT_AUTO, 0) != 1 || videoGetResolution(modes[i], &r)) continue;
        videoConfiguration c; memset(&c, 0, sizeof c); c.resolution = modes[i]; c.format = VIDEO_BUFFER_FORMAT_XRGB; c.aspect = VIDEO_ASPECT_AUTO; c.pitch = r.width * 4;
        if (videoConfigure(VIDEO_PRIMARY, &c, NULL, 0)) continue;
        rsx_w = r.width; rsx_h = r.height; return 1;
    }
    return 0;
}
void *rsx_alloc(u32 bytes, u32 *offset) { void *p = rsxMemalign(128, (bytes + 127) & ~127u); if (p) { u32 o; rsxAddressToOffset(p, &o); *offset = o; } return p; }
void rsx_free(void *p) { rsxFree(p); }
int rsx_open(void) {
    void *host = memalign(1 << 20, HOST); if (!host) return 0;
    rsxInit(&ctx, LIBRARY, HOST, host); if (!ctx) return 0;
    for (int i = 0; i < SEGMENTS; i++) { segment[i] = (u32 *)((u8 *)host + SEGMENT_START + i * SEGMENT); u32 o; rsxAddressToOffset(segment[i], &o); segment_at[i] = o; }
    next_segment(1); if (!set_mode()) return 0;
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    for (int i = 0; i < 2; i++) {
        ring[i] = rsx_alloc(RING, &ring_at[i]); void *p = rsx_alloc(rsx_w * 4 * ((rsx_h + 63) & ~63), &colour[i]); if (!p || !ring[i]) return 0;
        memset(p, 0, rsx_w * 4 * rsx_h); gcmSetDisplayBuffer(i, colour[i], rsx_w * 4, rsx_w, rsx_h);
    }
    gcmResetFlipStatus(); k_log("the screen is %u x %u", rsx_w, rsx_h); return 1;
}
void rsx_target(u32 c, u32 pitch, u32 d, u32 dpitch, u32 w, u32 h) {
    gcmSurface s; memset(&s, 0, sizeof s); s.colorFormat = GCM_SURFACE_A8R8G8B8; s.colorTarget = GCM_SURFACE_TARGET_0;
    for (int i = 0; i < 4; i++) { s.colorLocation[i] = GCM_LOCATION_RSX; s.colorPitch[i] = 64; }
    s.colorOffset[0] = c; s.colorPitch[0] = pitch; s.depthFormat = GCM_SURFACE_ZETA_Z24S8; s.depthLocation = GCM_LOCATION_RSX; s.depthOffset = d; s.depthPitch = dpitch;
    s.type = GCM_SURFACE_TYPE_LINEAR; s.antiAlias = GCM_SURFACE_CENTER_1; s.width = w; s.height = h; TOOLKIT(rsxSetSurface(ctx, &s));
}
u32 rsx_back(void) { return colour[back]; }
void rsx_show(void) {
    if (flipping) while (gcmGetFlipStatus()) sysUsleep(100);
    gcmResetFlipStatus(); frame_label[back] = put_label();
    TOOLKIT(gcmSetFlip(ctx, back); rsxFlushBuffer(ctx); gcmSetWaitFlip(ctx));
    flipping = 1; back ^= 1; if (frame_label[back]) wait_label(frame_label[back]);      // it may still read what this half of the ring holds
    used = 0; rsx_turn++;
}
void rsx_reserve(u32 bytes) { if (bytes > RING) k_fatal("a draw of %u bytes", bytes); if (used + bytes > RING) { rsx_finish(); used = 0; rsx_turn++; } }
void *rsx_ring(u32 bytes, u32 *offset) { void *p = ring[back] + used; *offset = ring_at[back] + used; used += (bytes + 127) & ~127u; return p; }
