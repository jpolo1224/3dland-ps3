// What the 3DS's graphics chip is asked to do. For now: listened to, the memory work done, nothing drawn.
#include "g3.h"
static u32 seen[128][5]; static int nseen;
static int new_one(u32 a, u32 b, u32 c, u32 d, u32 e) {
    for (int i = 0; i < nseen; i++) if (seen[i][0] == a && seen[i][1] == b && seen[i][2] == c && seen[i][3] == d && seen[i][4] == e) return 0;
    if (nseen < 128) { u32 v[5] = { a, b, c, d, e }; memcpy(seen[nseen++], v, 20); return 1; }
    return 0;
}
void gpu_init(void) {}
static u32 regs[0x300], lists, draws;
void gpu_list(const u32 *w, u32 va, u32 bytes) {
    (void)va; u32 n = bytes / 4; lists++;
    for (u32 i = 0; i + 1 < n;) {
        u32 v = w[i], h = w[i + 1], id = h & 0xffff, more = h >> 20 & 0x7ff, seq = h >> 31; i += 2;
        for (u32 k = 0;; k++) { if (id < 0x300) regs[id] = v; if (id == 0x22E || id == 0x22F) draws++; if (k == more || i >= n) break; v = w[i++]; if (seq) id++; }
        if (more & 1) i++;                       // in pairs of words
    }
    if (!(lists % 500)) k_log("%u lists, %u draws", lists, draws);
}
void gpu_fill(u32 from, u32 to, u32 value, u32 control) {
    if (new_one(2, from, to, value, control)) k_log("fill %08x-%08x with %08x (%x)", from, to, value, control);
    if (to <= from) return;
    int k = control >> 8 & 3; if (k == 1) { for (u32 a = from; a + 3 <= to; a += 3) { wr8(a, value); wr8(a + 1, value >> 8); wr8(a + 2, value >> 16); } return; }
    if (!k) value = (value & 0xffff) | value << 16;
    for (u32 *p = P(from), *e = P(to); p < e; p++) *p = value;
}
void gpu_transfer(u32 in, u32 out, u32 id, u32 od, u32 flags) { if (new_one(in, out, id, od, flags)) k_log("transfer %08x (%ux%u) -> %08x (%ux%u) %08x", in, id & 0xffff, id >> 16, out, od & 0xffff, od >> 16, flags); }
void gpu_copy(u32 in, u32 out, u32 size, u32 ig, u32 og) {
    if (new_one(in, out, size, ig, og)) k_log("copy %08x -> %08x %x bytes %08x %08x", in, out, size, ig, og);
    u32 iw = (ig & 0xffff) * 16, is = (ig >> 16) * 16, ow = (og & 0xffff) * 16, os = (og >> 16) * 16;
    if (!iw || !ow) { g_copy(out, in, size); return; }
    for (u32 ir = iw, orr = ow; size;) { u32 n = ir < orr ? ir : orr; if (n > size) n = size; g_copy(out, in, n); size -= n; in += n; out += n; ir -= n; orr -= n; if (!ir) { in += is; ir = iw; } if (!orr) { out += os; orr = ow; } }
}
