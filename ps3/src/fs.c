// The game's own files (inside the player's copy, a decrypted .cci/.3ds) and its saves.
// After 3DNewLand's native/runtime/fs.c, main.c and dump.c (GPL-3.0-or-later).
#include "g3.h"
#include <dirent.h>
#include <errno.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ppu-lv2.h>
#include <lv2/mutex.h>
#include <lv2/sysfs.h>

#define USRDIR "/dev_hdd0/game/SM3LPS301/USRDIR"
#define RES_NOT_FOUND 0xC8804478u
#define RES_ARCH_NOT_FOUND 0xC8804464u
#define RES_EXISTS 0xC82044BEu
#define RES_UNSUPPORTED 0xE0C04702u
#define RES_NOT_FORMATTED 0xC8A04554u

static s32 game = -1; static u64 ncch, romfs_at, romfs_size; static u8 ex[0x800]; static u32 exefs;
static sys_lwmutex_t F;
static u32 le32(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static u32 raw_read(u64 at, void *to, u32 n) {      // bytes as the file has them
    u64 pos, got = 0; sysLwMutexLock(&F, 0);
    if (sysLv2FsLSeek64(game, at, SEEK_SET, &pos) || sysLv2FsRead(game, to, n, &got)) got = 0;
    sysLwMutexUnlock(&F); return (u32)got;
}
static u32 game_read(u64 at, u32 to, u32 n) {       // into the 3DS's memory
    u32 done = 0;
    if (!(to & 3) && n >= 4) { u32 m = n & ~3u; done = raw_read(at, P(to), m); if (done == m) g_swap_words(to, m); else { k_log("reading the game file stopped after %u of %u bytes", done, m); g_swap_words(to, done & ~3u); return done & ~3u; } }
    while (done < n) { u8 b[512]; u32 k = n - done > sizeof b ? sizeof b : n - done, g = raw_read(at + done, b, k); g_put(to + done, b, g); done += g; if (g < k) break; }
    return done;
}
int fs_open_game(const char *path) {
    sys_lwmutex_attr_t a; memset(&a, 0, sizeof a); a.attr_protocol = SYS_LWMUTEX_ATTR_PROTOCOL; a.attr_recursive = SYS_LWMUTEX_ATTR_RECURSIVE; a.name[0] = 'F'; sysLwMutexCreate(&F, &a);
    u8 h[0x200], iv[0x60];
    if (sysLv2FsOpen(path, SYS_O_RDONLY, &game, 0, 0, 0)) return k_log("no game file at %s", path), -1;
    if (raw_read(0, h, 0x200) != 0x200) return k_log("the game file can't be read"), -1;
    if (!memcmp(h + 0x100, "NCSD", 4)) { ncch = (u64)le32(h + 0x120) * 0x200; raw_read(ncch, h, 0x200); }
    if (memcmp(h + 0x100, "NCCH", 4)) return k_log("the game file is not a 3DS game"), -1;
    if (!(h[0x18F] & 4)) return k_log("the game file is still encrypted"), -1;
    k_log("game: %.10s", h + 0x150);
    exefs = le32(h + 0x1A0) * 0x200; raw_read(ncch + 0x200, ex, sizeof ex);
    u64 at = ncch + (u64)le32(h + 0x1B0) * 0x200; raw_read(at, iv, sizeof iv);
    if (memcmp(iv, "IVFC", 4)) return k_log("the game file has no files in it"), -1;
    u32 block = 1u << le32(iv + 0x4C); romfs_at = at + ((0x60 + le32(iv + 8) + block - 1) & ~(u64)(block - 1)); romfs_size = le32(iv + 0x44);
    return 0;
}
int fs_load_code(void) {
    u8 e[0x200]; raw_read(ncch + exefs, e, sizeof e);
    for (int i = 0; i < 10; i++) {
        if (memcmp(e + 16 * i, ".code\0\0\0", 8)) continue;
        u32 packed = le32(e + 16 * i + 12), n = packed; u8 *b = (u8 *)P(VA_IMAGE), last[8];   // unpacked in place, then turned into words
        if (packed > VA_IMAGE_END - VA_IMAGE || raw_read(ncch + exefs + 0x200 + le32(e + 16 * i + 8), b, packed) != packed) return k_log("the program can't be read"), -1;
        if (ex[0xD] & 1) {
            memcpy(last, b + packed - 8, 8); u32 info = le32(last), header = info >> 24; n = packed + le32(last + 4);
            if (n > VA_IMAGE_END - VA_IMAGE) return k_log("the program is too large"), -1;
            s64 rd = (s64)packed - header, wr = n, stop = (s64)packed - (info & 0xFFFFFF);
            while (rd > stop) {
                u8 f = b[--rd];
                for (int k = 0; k < 8 && rd > stop; k++, f <<= 1) {
                    if (f & 0x80) { rd -= 2; u32 pair = b[rd] | b[rd + 1] << 8, len = (pair >> 12) + 3, dist = (pair & 0xFFF) + 2; for (u32 q = 0; q < len; q++) { wr--; b[wr] = b[wr + dist + 1]; } }
                    else b[--wr] = b[--rd];
                }
            }
        }
        g_swap_words(VA_IMAGE, (n + 3) & ~3u);
        u32 h = 0; for (u32 a = VA_IMAGE; a < 0x3A2000u; a += 4) h = (h << 5 | h >> 27) ^ rd32(a);
        k_log("program: %u bytes, sum %08x, main thread's priority %d", n, h, ex[0x20F]);
        extern const u32 game_code_sum; if (h != game_code_sum) return k_log("this is not the version the port is made for (USA, revision 1)"), -1;
        k_region(le32(ex + 0x10), le32(ex + 0x14) * 0x1000, 5, 4); k_region(le32(ex + 0x20), le32(ex + 0x24) * 0x1000, 1, 4);
        k_region(le32(ex + 0x30), le32(ex + 0x34) * 0x1000 + ((le32(ex + 0x3C) + 0xfff) & ~0xfffu), 3, 5); k_region(VA_STACK_TOP - le32(ex + 0x1C), le32(ex + 0x1C), 3, 5);
        return ex[0x20F];
    }
    return k_log("no program in the game file"), -1;
}

// ---- archives and files as the game sees them
typedef struct { u32 id; char root[192]; } Archive;
typedef struct { int romfs; FILE *f; } File;
typedef struct { DIR *d; char path[256]; } Dir;
static Archive archives[32]; static u32 priority;
static void make_dirs(const char *p) { char b[256]; snprintf(b, sizeof b, "%s", p); for (char *q = b + sizeof USRDIR; *q; q++) if (*q == '/') { *q = 0; mkdir(b, 0777); *q = '/'; } mkdir(b, 0777); }
static void text_path(u32 type, u32 size, u32 at, char *o, size_t cap) {
    size_t n = 0; if (!cap) return;
    if (type == 3) for (u32 i = 0; i < size && n + 1 < cap && rd8(at + i); i++) o[n++] = (char)rd8(at + i);
    else if (type == 4) for (u32 i = 0; i + 1 < size && n + 4 < cap; i += 2) { u32 c = rd16(at + i); if (!c) break; if (c < 0x80) o[n++] = (char)c; else { o[n++] = (char)(0xe0 | c >> 12); o[n++] = (char)(0x80 | (c >> 6 & 63)); o[n++] = (char)(0x80 | (c & 63)); } }
    else if (type == 2) for (u32 i = 0; i < size && n + 3 < cap; i++) n += (size_t)snprintf(o + n, cap - n, "%02x", rd8(at + i));
    o[n] = 0;
}
static u32 open_archive(u32 id, u32 type, u32 size, u32 at, u32 *slot) {
    u32 i = 1; while (i < 32 && archives[i].id) i++;
    if (i == 32) return RES_UNSUPPORTED;
    Archive *a = &archives[i]; a->root[0] = 0;
    if (id == 0x2345678A && type == 2 && size >= 8) {       // a system title's files: the open-source ones
        const char *f = rd32(at) == 0x00010202 ? "mii.app.romfs" : rd32(at) == 0x00010302 ? "bad_word_list.app.romfs" : 0;
        if (!f) { k_log("system title %08x is not there", rd32(at)); return RES_ARCH_NOT_FOUND; }
        snprintf(a->root, sizeof a->root, USRDIR "/sysdata/%s", f);
    } else if (id != 3) {
        char sub[96]; text_path(type, size, at, sub, sizeof sub);
        const char *kind = id == 4 ? "savedata" : id == 9 ? "sdmc" : id == 6 || id == 7 ? "extdata" : 0;
        if (!kind) { k_log("archive %x (%s) is not there", id, sub); return RES_UNSUPPORTED; }
        snprintf(a->root, sizeof a->root, USRDIR "/save/%s%s%s", kind, sub[0] ? "/" : "", sub); make_dirs(a->root);
    }
    a->id = id; *slot = i; return RES_OK;
}
static void file_handle(struct KThread *t, u32 *cmd, KObject *s);
static void dir_handle(struct KThread *t, u32 *cmd, KObject *s);
static void file_closed(KObject *s) { File *f = s->state; if (f) { if (f->f) fclose(f->f); free(f); } }
static void dir_closed(KObject *s) { Dir *d = s->state; if (d) { if (d->d) closedir(d->d); free(d); } }
static const Service file_service = { "a file", file_handle, file_closed }, dir_service = { "a folder", dir_handle, dir_closed };
static u32 session(const Service *v, void *state) { KObject *o = k_alloc(KO_SESSION); o->svc = v; o->state = state; return k_new_handle(o); }
static Archive *arch(u32 i) { return i && i < 32 && archives[i].id ? &archives[i] : 0; }
static void full(Archive *a, u32 type, u32 size, u32 at, char *p, size_t cap) { char r[128]; text_path(type, size, at, r, sizeof r); snprintf(p, cap, "%s%s", a->root, r); }
static u32 open_file(Archive *a, u32 type, u32 size, u32 at, u32 flags, u32 *h) {
    File *f = calloc(1, sizeof *f);
    if (a->id == 3) f->romfs = 1;
    else {
        char p[320]; if (a->id == 0x2345678A) snprintf(p, sizeof p, "%s", a->root); else full(a, type, size, at, p, sizeof p);
        f->f = fopen(p, flags & 2 ? "r+b" : "rb"); if (!f->f && flags & 4) f->f = fopen(p, "w+b");
        k_log("file %s: %s", p + sizeof USRDIR, f->f ? "open" : "not there");
        if (!f->f) { free(f); return RES_NOT_FOUND; }
    }
    *h = session(&file_service, f); return RES_OK;
}
static void done(u32 *cmd, u32 res) { cmd[0] = HDR(cmd[0] >> 16, 1, 0); cmd[1] = res; }
static void give(u32 *cmd, u32 res, u32 h) { cmd[0] = HDR(cmd[0] >> 16, 1, 2); cmd[1] = res; cmd[2] = 0x10; cmd[3] = h; }
void fs_user_handle(struct KThread *t, u32 *cmd, KObject *s) {
    (void)t; (void)s; u32 id = cmd[0] >> 16, h = 0, i = 0, r; Archive *a; char p[320]; FILE *f;
    switch (id) {
    case 0x801: case 0x839: case 0x861: case 0x80D: case 0x83F: done(cmd, RES_OK); return;
    case 0x802: a = arch(cmd[2]); r = a ? open_file(a, cmd[4], cmd[5], cmd[9], cmd[6], &h) : RES_ARCH_NOT_FOUND; give(cmd, r, h); return;
    case 0x803: r = open_archive(cmd[2], cmd[3], cmd[4], cmd[10], &i); if (!r) { r = open_file(&archives[i], cmd[5], cmd[6], cmd[12], cmd[7], &h); archives[i].id = 0; } give(cmd, r, h); return;
    case 0x804: a = arch(cmd[2]); if (a) full(a, cmd[4], cmd[5], cmd[7], p, sizeof p); done(cmd, a && !remove(p) ? RES_OK : RES_NOT_FOUND); return;
    case 0x806: a = arch(cmd[2]); if (a) full(a, cmd[4], cmd[5], cmd[7], p, sizeof p); done(cmd, a && !rmdir(p) ? RES_OK : RES_NOT_FOUND); return;
    case 0x809: a = arch(cmd[2]); if (a) full(a, cmd[4], cmd[5], cmd[8], p, sizeof p); done(cmd, a && (!mkdir(p, 0777) || errno == EEXIST) ? RES_OK : RES_NOT_FOUND); return;
    case 0x808:
        if (!(a = arch(cmd[2]))) { done(cmd, RES_ARCH_NOT_FOUND); return; }
        full(a, cmd[4], cmd[5], cmd[10], p, sizeof p); r = RES_NOT_FOUND;
        if ((f = fopen(p, "rb"))) { fclose(f); r = RES_EXISTS; }
        else if ((f = fopen(p, "wb"))) { static const u8 z[1024]; for (u32 n = cmd[7]; n;) { u32 k = n > sizeof z ? sizeof z : n; fwrite(z, 1, k, f); n -= k; } fclose(f); r = RES_OK; }
        k_log("file %s: made, %u bytes (%x)", p + sizeof USRDIR, cmd[7], r); done(cmd, r); return;
    case 0x80B: {
        r = RES_NOT_FOUND; if ((a = arch(cmd[1]))) { Dir *d = calloc(1, sizeof *d); full(a, cmd[3], cmd[4], cmd[6], d->path, sizeof d->path); d->d = opendir(d->path); if (d->d) { h = session(&dir_service, d); r = RES_OK; } else free(d); }
        give(cmd, r, h); return;
    }
    case 0x80C: r = open_archive(cmd[1], cmd[2], cmd[3], cmd[5], &i); cmd[0] = HDR(id, 3, 0); cmd[1] = r; cmd[2] = i; cmd[3] = 0; return;
    case 0x80E: if ((a = arch(cmd[1]))) a->id = 0; done(cmd, RES_OK); return;
    case 0x80F: make_dirs(USRDIR "/save/savedata"); done(cmd, RES_OK); return;
    case 0x812: cmd[0] = HDR(id, 3, 0); cmd[1] = RES_OK; cmd[2] = 0x10000000; cmd[3] = 0; return;
    case 0x817: case 0x818: cmd[0] = HDR(id, 2, 0); cmd[1] = RES_OK; cmd[2] = 0; return;
    case 0x845: {                                           // how the save was formatted, if it was
        u32 v[4]; int ok = cmd[1] == 4 && (f = fopen(USRDIR "/save/savedata/format.bin", "rb"));
        if (ok) { ok = fread(v, 16, 1, f) == 1; fclose(f); }
        if (!ok) { done(cmd, RES_NOT_FORMATTED); return; }
        cmd[0] = HDR(id, 5, 0); cmd[1] = RES_OK; cmd[2] = v[0]; cmd[3] = v[1]; cmd[4] = v[2]; cmd[5] = v[3]; return;
    }
    case 0x84C: {
        if (cmd[1] != 4) { done(cmd, RES_UNSUPPORTED); return; }
        make_dirs(USRDIR "/save/savedata"); DIR *d = opendir(USRDIR "/save/savedata"); struct dirent *e;
        while (d && (e = readdir(d))) if (e->d_name[0] != '.') { snprintf(p, sizeof p, USRDIR "/save/savedata/%s", e->d_name); remove(p); }
        if (d) closedir(d);
        u32 v[4] = { cmd[4] * 0x200, cmd[5], cmd[6], cmd[9] & 0xFF }; if ((f = fopen(USRDIR "/save/savedata/format.bin", "wb"))) { fwrite(v, 16, 1, f); fclose(f); }
        k_log("a new save: %u blocks, %u files", cmd[4], cmd[6]); done(cmd, RES_OK); return;
    }
    case 0x862: priority = cmd[1]; done(cmd, RES_OK); return;
    case 0x863: cmd[0] = HDR(id, 2, 0); cmd[1] = RES_OK; cmd[2] = priority; return;
    default: k_log("fs:USER: request %08x is answered with nothing", cmd[0]); done(cmd, RES_OK);
    }
}
static u32 file_size(FILE *f) { fseek(f, 0, SEEK_END); long n = ftell(f); return n < 0 ? 0 : (u32)n; }
static void file_handle(struct KThread *t, u32 *cmd, KObject *s) {
    File *f = s->state; u32 id = cmd[0] >> 16;
    switch (id) {
    case 0x802: {                                           // Read(offset, size, to); the others run meanwhile
        u64 at = cmd[1] | (u64)cmd[2] << 32; u32 size = cmd[3], to = cmd[5], n = 0; k_outside(t);
        if (f->romfs) { u32 k = at >= romfs_size ? 0 : size > romfs_size - at ? (u32)(romfs_size - at) : size; n = k ? game_read(romfs_at + at, to, k) : 0; }
        else if (f->f) { u8 *b = malloc(size ? size : 1); fseek(f->f, (long)at, SEEK_SET); n = (u32)fread(b, 1, size, f->f); g_put(to, b, n); free(b); }
        k_inside(t); cmd[0] = HDR(id, 2, 2); cmd[1] = RES_OK; cmd[2] = n; cmd[3] = size << 4 | 0xC; cmd[4] = to; return;
    }
    case 0x803: {
        u64 at = cmd[1] | (u64)cmd[2] << 32; u32 size = cmd[3], from = cmd[6], n = 0;
        if (f->f) { u8 *b = malloc(size ? size : 1); g_get(b, from, size); k_outside(t); fseek(f->f, (long)at, SEEK_SET); n = (u32)fwrite(b, 1, size, f->f); fflush(f->f); k_inside(t); free(b); }
        cmd[0] = HDR(id, 2, 2); cmd[1] = f->f ? RES_OK : RES_UNSUPPORTED; cmd[2] = n; cmd[3] = size << 4 | 0xA; cmd[4] = from; return;
    }
    case 0x804: cmd[2] = f->romfs ? (u32)romfs_size : f->f ? file_size(f->f) : 0; cmd[0] = HDR(id, 3, 0); cmd[1] = RES_OK; cmd[3] = 0; return;
    case 0x805: if (f->f) { fflush(f->f); ftruncate(fileno(f->f), (off_t)cmd[1]); } done(cmd, RES_OK); return;
    case 0x808: if (f->f) fclose(f->f); f->f = 0; done(cmd, RES_OK); return;
    case 0x809: if (f->f) fflush(f->f); done(cmd, RES_OK); return;
    case 0x80A: done(cmd, RES_OK); return;
    case 0x80C: { File *g = calloc(1, sizeof *g); g->romfs = f->romfs; if (!f->romfs) k_log("a second look at a file of ours: not there"); give(cmd, RES_OK, session(&file_service, g)); return; }
    default: k_log("a file: request %08x is answered with nothing", cmd[0]); done(cmd, RES_OK);
    }
}
static void dir_handle(struct KThread *t, u32 *cmd, KObject *s) {
    (void)t; Dir *d = s->state; u32 id = cmd[0] >> 16;
    if (id == 0x801) {
        u32 count = cmd[1], to = cmd[3], n = 0; struct dirent *e;
        while (n < count && d->d && (e = readdir(d->d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || !strcmp(e->d_name, "format.bin")) continue;
            u32 at = to + n++ * 0x228; for (u32 i = 0; i < 0x228; i += 4) wr32(at + i, 0);
            for (u32 i = 0; e->d_name[i] && i < 0x105; i++) wr16(at + 2 * i, (u8)e->d_name[i]);
            char p[600]; struct stat st; snprintf(p, sizeof p, "%s/%s", d->path, e->d_name); if (!stat(p, &st)) { wr8(at + 0x21C, S_ISDIR(st.st_mode)); wr32(at + 0x220, (u32)st.st_size); }
        }
        cmd[0] = HDR(id, 2, 2); cmd[1] = RES_OK; cmd[2] = n; cmd[3] = count * 0x228 << 4 | 0xC; cmd[4] = to; return;
    }
    if (id == 0x802 && d->d) { closedir(d->d); d->d = 0; }
    done(cmd, RES_OK);
}
