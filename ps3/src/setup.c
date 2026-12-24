// The first start: the player's own game file is copied from a USB drive, and later any HD textures found there. After the
// NSMBW port's import.cpp.
#include "g3.h"
#include "rsx.h"
#include "setup.h"
#include <dirent.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <ppu-lv2.h>
#include <rsx/rsx.h>
#include <rsx/nv40.h>
#include <sys/process.h>
#include <sysutil/msg.h>
#include <sysutil/sysutil.h>
#define USRDIR "/dev_hdd0/game/SM3LPS301/USRDIR"
#define GAME USRDIR "/game.cci"
#define TEXT_SIZE 0x2A177Cu
enum { NOTHING, GOOD, OTHER, LOCKED };          // OTHER: the game from another region or revision; LOCKED: still encrypted
static int ends(const char *s, const char *with) { size_t n = strlen(s), m = strlen(with); return n > m && !strcasecmp(s + n - m, with); }
static int folder(const char *p) { struct stat st; return !stat(p, &st) && S_ISDIR(st.st_mode); }
static s64 size_of(const char *p) { struct stat st; return stat(p, &st) || S_ISDIR(st.st_mode) ? -1 : (s64)st.st_size; }
static u32 le(const u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24; }
static int kind(const char *p) {
    static u8 h[0x200], x[0x200]; FILE *f = fopen(p, "rb"); if (!f) return NOTHING; int k = NOTHING; u32 at = 0;
    if (fread(h, 1, 0x200, f) == 0x200) {
        if (!memcmp(h + 0x100, "NCSD", 4)) { at = le(h + 0x120) * 0x200; if (fseek(f, at, SEEK_SET) || fread(h, 1, 0x200, f) != 0x200) memset(h, 0, sizeof h); }
        if (!memcmp(h + 0x100, "NCCH", 4) && !memcmp(h + 0x150, "CTR-P-ARE", 9)) {
            k = !(h[0x18F] & 4) ? LOCKED : h[0x159] == 'E' ? GOOD : OTHER;
            // the revision this port was made for: the program's size, unpacked or not, is in its own header
            if (k == GOOD && (fseek(f, at + 0x200, SEEK_SET) || fread(x, 1, 0x200, f) != 0x200)) k = NOTHING; if (k == GOOD && (le(x + 0x10) != 0x100000 || le(x + 0x18) != TEXT_SIZE)) k = OTHER;
        }
    }
    fclose(f); return k;
}
// The files of one depth only: a drive may hold whole PS3 games too, so what lies near its top is looked at first
static int look(const char *dir, int depth, int *left, char *found, int n) {
    DIR *d = opendir(dir); struct dirent *e; int best = NOTHING; if (!d) return best;
    while (best != GOOD && *left > 0 && (e = readdir(d))) {
        char p[512]; if (e->d_name[0] == '.' || (size_t)snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= sizeof p) continue; --*left; int k = NOTHING;
        if (ends(p, ".cci") || ends(p, ".3ds") || ends(p, ".cxi") || ends(p, ".app")) { if (depth) continue; k = kind(p); k_log("setup: %s is %s", p, k == GOOD ? "the game" : k == OTHER ? "another version of it" : k == LOCKED ? "still encrypted" : "something else"); if (k == GOOD) snprintf(found, n, "%s", p); } else if (depth && folder(p)) k = look(p, depth - 1, left, found, n);
        if (k == GOOD || best == NOTHING) best = k;
    }
    closedir(d); return best;
}
static void event(u64 status, u64 param, void *p) { (void)param; (void)p; if (status == SYSUTIL_EXIT_GAME) sysProcessExit(0); }
static int screen(void) { static int up = -1; if (up < 0) { up = rsx_open(); if (up) sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, event, 0); } return up; }
static void show(void) { rsx_room(); rsx_target(rsx_back(), rsx_pitch, rsx_back(), rsx_pitch, rsx_w, rsx_h, 1); rsx_cmd(NV40TCL_SCISSOR_HORIZ, 2); rsx_word(rsx_w << 16); rsx_word(rsx_h << 16); rsx_reg(NV40TCL_COLOR_MASK, 0x01010101); rsx_reg(NV40TCL_CLEAR_VALUE_COLOR, 0); rsx_reg(NV40TCL_CLEAR_BUFFERS, 0xF0); rsx_show(); sysUtilCheckCallback(); }
static volatile int answer; static void answered(msgButton b, void *p) { (void)p; answer = b == MSG_DIALOG_BTN_YES ? 1 : 2; }
static int ask(const char *text, int question) {
    if (!screen()) return 0; answer = 0; show(); if (msgDialogOpen2(MSG_DIALOG_NORMAL | (question ? MSG_DIALOG_BTN_TYPE_YESNO : MSG_DIALOG_BTN_TYPE_OK), text, answered, 0, 0)) return 0;
    while (!answer) show(); for (int i = 0; i < 20; i++) show(); return answer == 1;
}
static u64 space(void) { u64 all = 0, ours = 0; lv2syscall3(840, (u64)(uintptr_t)"/dev_hdd0", (u64)(uintptr_t)&all, (u64)(uintptr_t)&ours); return p1 ? 0 : ours; }
static int copy(const char *from, const char *to, const char *say) {
    enum { PIECE = 1 << 20 }; s64 size = size_of(from); char part[560], t[200]; if (size <= 0 || !screen()) return 0;
    if (space() < (u64)size + (64 << 20)) { snprintf(t, sizeof t, "There is not enough free space on the console. This needs %u MB.", (u32)(size >> 20) + 64); ask(t, 0); return 0; }
    snprintf(part, sizeof part, "%s.part", to); FILE *in = fopen(from, "rb"), *out = fopen(part, "wb"); char *b = memalign(128, PIECE); int ok = in && out && b, at = 0; if (in) setvbuf(in, 0, _IONBF, 0); if (out) setvbuf(out, 0, _IONBF, 0);
    show(); int bar = !msgDialogOpen2(MSG_DIALOG_MUTE_ON | MSG_DIALOG_SINGLE_PROGRESSBAR | MSG_DIALOG_DISABLE_CANCEL_ON, say, 0, 0, 0);
    for (s64 done = 0; ok && done < size;) { size_t n = size - done < PIECE ? size - done : PIECE; ok = fread(b, 1, n, in) == n && fwrite(b, 1, n, out) == n; done += n; int now = done * 100 / size; if (bar && now > at) { msgDialogProgressBarInc(MSG_PROGRESSBAR_INDEX0, now - at); at = now; } show(); }
    if (in) fclose(in); if (out && fclose(out)) ok = 0; free(b); if (bar) msgDialogAbort(); for (int i = 0; i < 20; i++) show();
    ok = ok && size_of(part) == size && !rename(part, to); if (!ok) { remove(part); ask("The file could not be copied. Check the USB drive and try again.", 0); } k_log("setup: %s %s", to, ok ? "copied" : "could not be copied"); return ok;
}
static void textures(void) {                    // <drive>/3dland/*.zip
    static char asked[8192]; FILE *f = fopen(USRDIR "/textures/asked.txt", "rb"); if (f) { asked[fread(asked, 1, sizeof asked - 1, f)] = 0; fclose(f); }
    for (int i = 0; i < 8; i++) {
        char dir[64]; snprintf(dir, sizeof dir, "/dev_usb%03d/3dland", i); DIR *d = opendir(dir); struct dirent *e; if (!d) continue;
        while ((e = readdir(d))) {
            char from[400], to[400], line[340], say[300]; if (e->d_name[0] == '.' || !ends(e->d_name, ".zip") || strlen(e->d_name) > 200) continue; snprintf(from, sizeof from, "%s/%s", dir, e->d_name); snprintf(to, sizeof to, USRDIR "/textures/%s", e->d_name);
            s64 size = size_of(from); snprintf(line, sizeof line, "%s %u\n", e->d_name, (u32)size); if (size <= 0 || size_of(to) >= 0 || strstr(asked, line)) continue; mkdir(USRDIR "/textures", 0777);
            snprintf(say, sizeof say, "HD textures found on the USB drive:\n%.100s (%u MB)\n\nCopy them to the console?", e->d_name, (u32)((size + (1 << 20) - 1) >> 20));
            if (!ask(say, 1)) { if ((f = fopen(USRDIR "/textures/asked.txt", "ab"))) { fputs(line, f); fclose(f); } continue; }
            copy(from, to, "Copying the HD textures. Leave the USB drive plugged in.");
        }
        closedir(d);
    }
}
int setup_files(void) {
    while (kind(GAME) != GOOD) {
        char found[512]; int k = kind(GAME), drives = 0;
        for (int i = 0; i < 8; i++) { char d[32]; snprintf(d, sizeof d, "/dev_usb%03d", i); if (folder(d)) { drives++; k_log("setup: %s is there", d); } }
        for (int depth = 0; depth < 4 && drives; depth++) for (int i = 0; i < 8 && k != GOOD; i++) { char d[32]; snprintf(d, sizeof d, "/dev_usb%03d", i); int left = 5000, n = folder(d) ? look(d, depth, &left, found, sizeof found) : NOTHING; if (n != NOTHING) k = n; }
        k_log("setup: the game is not on the console yet (%d)", k); if (k == GOOD && copy(found, GAME, "Copying the game to the console. This is only done once.\nLeave the USB drive plugged in.")) continue;
        if (!ask(k == GOOD ? "Try to copy the game again?" : k == OTHER ? "This is another version of Super Mario 3D Land. The game needs the US version, revision 1.\n\nLook again?"
            : k == LOCKED ? "This copy of the game is still encrypted. It has to be decrypted first.\n\nLook again?" : !drives ? "No USB drive was found.\n\nThe PS3 only reads drives formatted as FAT32. Copy your own Super Mario 3D Land (US version, a decrypted .3ds or .cci file) to one and plug it in.\n\nLook again?"
            : "The USB drive was found, but the game file was not.\n\nCopy your own Super Mario 3D Land (US version, a decrypted .3ds or .cci file) to the drive, outside of any folder.\n\nLook again?", 1)) return 0;
    }
    textures(); return 1;
}
void setup_say(const char *text) { ask(text, 0); }
