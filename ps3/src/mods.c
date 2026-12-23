// After 3DNewLand's nl/coop.cpp (two players), nl/screen.cpp (the cheats) and nl/camera_fov.cpp (GPL-2.0-or-later), whose
// findings these are: where the game does what, and what has to be answered instead.
#include "mods.h"
#include "settings.h"
#include "buttons.h"
#include "single.h"     // touch.course: the title plays back a recorded run, which must go as it was recorded
#include <math.h>
volatile int game_ends;
static int valid(u32 a) { return !(a & 3) && ((a >= VA_IMAGE && a < VA_IMAGE_END) || (a >= VA_LINEAR && a < VA_LINEAR + g_linear_size) || (a >= VA_STACK_TOP - 0x40000 && a < VA_SHARED_END)); }
static u32 word(u32 a) { return valid(a) ? rd32(a) : 0; }
static void wrf(u32 a, float f) { union { float f; u32 u; } x = { f }; wr32(a, x.u); }
static float sreg(Cpu *c, int i) { union { u32 u; float f; } x = { c->s[i] }; return x.f; }
static void set_sreg(Cpu *c, int i, float f) { union { float f; u32 u; } x = { f }; c->s[i] = x.u; }
static float clamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

// ---- the camera: 16:9 with as much to see up and down as before, the zoom, and wider while two players are apart
static float own_fov[4], wide_fov[4]; static int pairs; static float coop_wide(void);
static void camera(Cpu *c) {
    if (set[S_TWO_SCREENS] || fabsf(sreg(c, 3) - 5.f / 3) > 1e-3f) return; float fov = sreg(c, 2); if (!(fov > .01f && fov < 2.5f)) return;
    float g = 16.f / 15 * coop_wide() / clamp(set[S_ZOOM] / 100.f, .7f, 1.5f), wide = 2 * atanf(g * tanf(fov / 2)); const float deg = 180 / 3.14159265f; set_sreg(c, 3, 16.f / 9); set_sreg(c, 2, wide);
    for (int i = 0; i < 4; i++) if (wide_fov[i] == wide * deg) return; int i = pairs++ & 3; own_fov[i] = fov * deg; wide_fov[i] = wide * deg;
}
static void own_camera(Cpu *c) { float v = sreg(c, 0); for (int i = 0; i < 4; i++) if (wide_fov[i] > 0 && fabsf(v - wide_fov[i]) < 1e-3f) { set_sreg(c, 0, own_fov[i]); return; } }

// ---- the cheats
static int full_time;
static u32 record(void) {
    static const u16 way[5] = { 0x14, 0x1c, 0x90, 0x1b0, 0x20 }; u32 r = word(word(0x28e68c)); for (int i = 0; i < 5; i++) r = word(r + way[i]); if (!r) return 0;
    u32 all = word(r + 4), i = word(r + 8); return all && i < 8 && valid(all + i * 96) ? all + i * 96 : 0;
}
static void keep_life(void) { u32 r = set[S_LIVES] ? record() : 0; if (r) wr16(r + 0x3e, rd16(r + 0x3e) + 1); }

// ---- two players
enum { REGISTER = 0x276868, COURSE_REGISTERS = 0x12355c, PLAYER_POS = 0x27a5c4, PLAYER = 0x189158, IS_LUIGI = 0x277ce4, NEW = 0x2932a8, CONSTRUCT = 0x2768a4, INIT_INFO = 0x27687c, PLAYER_SIZE = 0x15c, INIT_SPECIAL = 0x60,
       ACTOR_MOVES = 0x26df3c, MOVES = 0x132a58, CONTROL = 0x1326fc, ATTACK = 0x130430, MESSAGE = 0x1302c4, TAKE_LIFE = 0x138c38, FATAL_HIT = 0x3cd9a8, GET_PAD = 0x24edd0, CONTROLLERS = 0x3e26bc, MAKE_HEAP = 0x2911e0, COURSE_FILES = 0x24f454, WHICH_POOL = 0x2432a0,
       TRIGGER = 0, RELEASE = 4, HOLD = 0x10c, STICK = 0x118, PAD_BYTES = 0x130, STATUS = 0x98, ON_GROUND = 0, DYING = 4, SETUP = 0x14, TEARDOWN = 0x18, BUBBLE_WAIT = 45 };
static const struct { u32 at, had; } rooms[] = { { 0x3a916c, 1 }, { 0x3a917c, 8 }, { 0x3a918c, 8 }, { 0x3a919c, 32 }, { 0x3a91ac, 8 }, { 0x3a924c, 16 }, { 0x3a925c, 8 }, { 0x3a926c, 8 }, { 0x3a927c, 32 }, { 0x3a928c, 8 },
    { 0x3a941c, 8 }, { 0x3a943c, 32 }, { 0x3a944c, 16 }, { 0x3a94fc, 8 }, { 0x3a952c, 8 }, { 0x3a953c, 8 }, { 0x3a954c, 32 }, { 0x3a955c, 8 } };     // how many of the player's things the game's lists have room for
static struct { int on; struct { u32 actor, pad, held, normal, dying, since, back; volatile u32 bubble; } p[2]; u32 between, frames, apart; float share, widen, last[2][3]; int seen, luigi; u32 buttons; int x, y; } S;
static int can; static u8 who[MAX_THREADS], moving[MAX_THREADS]; static u32 asking[MAX_THREADS], skip[MAX_THREADS];
// The two are there for as long as the game's own word for the player is this course's: it is emptied as a scene ends, and the
// next one runs, and asks, well before its picture is up. (who: the second is being made, before the first is written there.)
static int there(void) { return S.on && word(word(0x3e23c4) + 0x5c) == S.p[0].actor; }
static int on(int t) { return S.on && (who[t] || there()); }
static float coop_wide(void) { return there() ? clamp(S.widen, 1, 1.5f) : 1; }
int mods_playing(void) { return there(); }
int mods_bubble(int p, const char **name) { if (!there() || !S.p[p].bubble) return 0; *name = (p ^ S.luigi) ? "Luigi" : "Mario"; return S.frames - S.p[p].since >= BUBBLE_WAIT ? 2 : 1; }
static u32 run(Cpu *c, u32 fn, u32 r0, u32 r1, u32 r2) {
    u32 h = host_of(fn); if (!h) { k_log("two players: %08x is no function", fn); return 0; }
    Cpu at = *c; c->r[0] = r0; c->r[1] = r1; c->r[2] = r2; c->r[13] = (at.r[13] - 0x40) & ~7u; c->r[14] = 0xFFFFFFF0u; guest_enter(c, h); u32 r = c->r[0]; *c = at; return r;
}
static int run_this(Cpu *c, int t, u32 pc) {    // the function just begun, whole
    Cpu at = *c; u32 h = host_of(pc); if (!h) return 0; skip[t] = pc; c->r[14] = 0xFFFFFFF0u; guest_enter(c, h); u32 r0 = c->r[0], r1 = c->r[1]; *c = at; c->r[0] = r0; c->r[1] = r1; return 1;
}
static u32 trans(u32 actor) { u32 pose = word(actor + 0x14); return valid(actor) && valid(pose) ? pose + 4 : 0; }
static u32 property(int p) { return word(word(S.p[p].actor + 0x74)); }
static float apart(u32 a, u32 b) { u32 p = trans(a), q = trans(b); if (!p || !q) return 1e30f; float x = rdf(p) - rdf(q), y = rdf(p + 4) - rdf(q + 4), z = rdf(p + 8) - rdf(q + 8); return x * x + y * y + z * z; }
static int in_play(int p) { return !S.p[p].bubble && !S.p[p].dying; }
static int lead(void) { return in_play(0) ? 0 : in_play(1) ? 1 : S.p[0].bubble ? 1 : 0; }
static u32 meant(int t) {                       // the player whoever asks for him means
    u32 a = S.p[0].actor, b = S.p[1].actor; if (who[t]) return b; if (moving[t]) return a;
    if (asking[t] && in_play(0) && in_play(1)) return apart(asking[t], b) < apart(asking[t], a) ? b : a; return lead() ? b : a;
}
static int camera_asks(u32 from) { static const u32 at[5][2] = { { 0x25becc, 0x25c040 }, { 0x2529b4, 0x252ab0 }, { 0x2cfbb4, 0x2cfc10 }, { 0x36f9a0, 0x36fba0 }, { 0x263abc, 0x264040 } }; for (int i = 0; i < 5; i++) if (from >= at[i][0] && from < at[i][1]) return 1; return 0; }
static u32 first_pad(void) { u32 all = word(CONTROLLERS), l = word(all + 0xd0) ? word(all + 0xd8) : 0, f = word(l); return valid(f) ? f + 4 : 0; }
static void second_pad(void) {
    input_second(&S.buttons, &S.x, &S.y); u32 from = first_pad(), to = S.p[1].pad; if (!from) return; float x = clamp(S.x / 156.f, -1, 1), y = clamp(S.y / 156.f, -1, 1);
    static const u8 bit[12] = { 0, 1, 12, 11, 19, 18, 16, 17, 14, 13, 3, 4 }; u32 hold = 0; for (int i = 0; i < 12; i++) if (S.buttons >> i & 1) hold |= 1u << bit[i]; if (y > .5f) hold |= 1 << 20; if (y < -.5f) hold |= 1 << 21; if (x < -.5f) hold |= 1 << 22; if (x > .5f) hold |= 1 << 23;
    memcpy(P(to), P(from), PAD_BYTES); wr32(to + TRIGGER, hold & ~S.p[1].held); wr32(to + RELEASE, S.p[1].held & ~hold); wr32(to + 8, 0); wr32(to + HOLD, hold); wrf(to + STICK, x); wrf(to + STICK + 4, y); S.p[1].held = hold;
}
static int ask(Cpu *c, int t, int p, u32 question) { u32 status = word(S.p[p].actor + STATUS), table = word(status), f = word(table + 4 * question); if (!f || !host_of(f)) return 0; int before = who[t]; who[t] = p; int yes = run(c, f, status, 0, 0) & 0xff; who[t] = before; return yes != 0; }
static u32 graph(int p) { return word(word(S.p[p].actor + STATUS) + 8); }
static void put_at(int p, const float at[3]) { u32 to[2] = { trans(S.p[p].actor), property(p) }; for (int i = 0; i < 2; i++) if (valid(to[i])) for (int k = 0; k < 3; k++) wrf(to[i] + 4 * k, at[k]); if (valid(to[1])) for (int k = 0; k < 12; k += 4) wrf(to[1] + 0x24 + k, 0); }
static int to_normal(Cpu *c, int t, int p) {    // out of what he was doing, as the game goes from one action to another
    u32 g = graph(p), now = word(g), normal = S.p[p].normal; if (!valid(now) || !valid(normal) || !now || !normal) return 0; if (now == normal) return 1;
    u32 was = word(now + 4), next = word(normal + 4), leave = word(word(was) + TEARDOWN), enter = word(word(next) + SETUP); if (!host_of(leave) || !host_of(enter)) return 0;
    int before = who[t]; who[t] = p; run(c, leave, was, 0, 0); wr32(g, normal); run(c, enter, next, 0, 0); who[t] = before; return 1;
}
static void to_bubble(Cpu *c, int t, int p, int died) {
    if (!to_normal(c, t, p)) return; u32 own = word(S.p[p].actor + 0x74); if (own) for (u32 k = 0; k < 0xf8; k += 4) { u32 part = word(own + k); if (part && word(part) == FATAL_HIT) wr8(part + 0x10, 0); }
    S.p[p].bubble = 1; S.p[p].dying = 0; S.p[p].since = S.frames; if (died) run(c, TAKE_LIFE, 0, 0, 0);
}
static void bubble_frame(int p, u32 pressed) {
    u32 other = trans(S.p[1 - p].actor), mine = trans(S.p[p].actor); if (!other || !mine || !in_play(1 - p)) return; u32 gone = S.frames - S.p[p].since; float pull = fminf(1, .05f + gone * .01f), at[3];
    for (int k = 0; k < 3; k++) { float to = rdf(other + 4 * k) + (k == 1 ? 260 + 12 * sinf(gone * .12f) : 0), is = rdf(mine + 4 * k); at[k] = is + (to - is) * pull; }
    put_at(p, at); if (gone < BUBBLE_WAIT || !(pressed & 3)) return; S.p[p].bubble = 0; S.p[p].back = S.frames;
}
static void frame_starts(Cpu *c, int t) {
    S.frames++; u32 a = trans(S.p[0].actor), b = trans(S.p[1].actor), at[2] = { a, b }; if (!a || !b || !valid(S.between)) return; float jump[2] = { 0, 0 };
    if (S.seen) for (int p = 0; p < 2; p++) for (int k = 0; k < 3; k++) { float d = rdf(at[p] + 4 * k) - S.last[p][k]; jump[p] += d * d; }
    for (int p = 0; p < 2; p++) {               // a pipe, a door, a warp box: the other one comes along
        const float far = 1200.f * 1200.f; if (!(jump[p] > far && jump[1 - p] < far && in_play(p) && !S.p[1 - p].dying)) continue; if (!S.p[1 - p].bubble) to_bubble(c, t, 1 - p, 0);
        if (S.p[1 - p].bubble) { float above[3] = { rdf(at[p]), rdf(at[p] + 4) + 260, rdf(at[p] + 8) }; put_at(1 - p, above); S.p[1 - p].since = S.frames; } S.apart = 0; break;
    }
    for (int p = 0; p < 2; p++) for (int k = 0; k < 3; k++) S.last[p][k] = rdf(at[p] + 4 * k); S.seen = 1;
    int both = in_play(0) && in_play(1); float far = both ? sqrtf(apart(S.p[0].actor, S.p[1].actor)) : 0; S.share += clamp((both ? .5f : lead() ? 1.f : 0.f) - S.share, -.025f, .025f);
    for (int k = 0; k < 12; k += 4) wrf(S.between + k, rdf(a + k) + (rdf(b + k) - rdf(a + k)) * S.share);
    S.widen += clamp(1 + .45f * clamp((far - 500) / 1200, 0, 1) - S.widen, -.01f, .015f); S.apart = far > 1700 ? S.apart + 1 : 0; if (far < 2600 && S.apart < 45) return;
    u32 pa = property(0), pb = property(1); float away = 0; if (valid(pa) && valid(pb)) for (int k = 0; k < 12; k += 4) away += (rdf(pa + 0x24 + k) + rdf(pb + 0x24 + k)) * (rdf(a + k) - rdf(b + k)); to_bubble(c, t, away >= 0 ? 1 : 0, 0); S.apart = 0;
}
static int movement(Cpu *c, int t) {
    if (!on(t) || who[t] || moving[t]) return 0; u32 self = c->r[0]; int p = self == S.p[1].actor ? 1 : self == S.p[0].actor ? 0 : -1; if (p < 0) return 0; if (p) second_pad(); else frame_starts(c, t);
    if (S.p[p].bubble) {
        u32 pad = p ? S.p[p].pad : first_pad(); bubble_frame(p, pad ? rd32(pad + TRIGGER) : 0);
        if (S.p[p].bubble) {                    // held where he is, his buttons do nothing
            u32 at = trans(S.p[p].actor); float spot[3] = { 0, 0, 0 }; for (int k = 0; at && k < 3; k++) spot[k] = rdf(at + 4 * k); u32 kept[PAD_BYTES / 4]; int quiet = pad && valid(pad + PAD_BYTES - 4);
            if (quiet) { memcpy(kept, P(pad), PAD_BYTES); static const u16 o[5] = { TRIGGER, RELEASE, HOLD, STICK, STICK + 4 }; for (int i = 0; i < 5; i++) wr32(pad + o[i], 0); }
            who[t] = p; moving[t] = 1; run_this(c, t, MOVES); who[t] = 0; moving[t] = 0; if (quiet) memcpy(P(pad), kept, PAD_BYTES); if (ask(c, t, p, DYING)) to_normal(c, t, p); if (at) put_at(p, spot); return 1;
        }
    }
    who[t] = p; moving[t] = 1; run_this(c, t, MOVES); who[t] = 0; moving[t] = 0; if (!S.p[p].normal && ask(c, t, p, ON_GROUND)) S.p[p].normal = word(graph(p));
    int dying = ask(c, t, p, DYING);
    if (dying && !S.p[p].dying && S.p[p].back && S.frames - S.p[p].back < 4 && in_play(1 - p) && to_normal(c, t, p)) { u32 o = trans(S.p[1 - p].actor); if (o) { float at[3] = { rdf(o), rdf(o + 4) + 5, rdf(o + 8) }; put_at(p, at); } return 1; }
    if (dying && !S.p[p].dying) { S.p[p].dying = 1; if (in_play(1 - p)) to_bubble(c, t, p, 1); } else if (!dying) S.p[p].dying = 0; return 1;
}
static int of_player(Cpu *c, int t, u32 pc) {
    if (!on(t)) return 0; u32 self = c->r[0]; int p = self == S.p[1].actor ? 1 : self == S.p[0].actor ? 0 : -1; if (p < 0) return 0;
    if (S.p[p].bubble && !(pc == CONTROL && moving[t] && who[t] == p)) { c->r[0] = 0; return 1; } if (p == who[t]) return 0;
    int before = who[t]; who[t] = p; run_this(c, t, pc); who[t] = before; return 1;
}
static void registers(Cpu *c, int t) {          // a course's player is made: a second one before him
    if (who[t]) return; u32 first = c->r[0]; memset(&S, 0, sizeof S); if (!set[S_COOP] || !can || c->r[14] != COURSE_REGISTERS || !valid(first)) return;
    u32 scene = c->r[6], info = c->r[13] + 0x38, name = word(word(scene + 0x20) + 8), second = run(c, NEW, PLAYER_SIZE, scene, 0), between = run(c, NEW, 12, scene, 0), pads[2] = { run(c, NEW, PAD_BYTES, scene, 0), run(c, NEW, PAD_BYTES, scene, 0) };
    if (!second || !between || !pads[0] || !pads[1] || !valid(second) || !valid(between) || !valid(pads[0]) || !valid(pads[1])) { k_log("no memory for a second player"); return; }
    int luigi = run(c, IS_LUIGI, 0, 0, 0) & 0xff; Cpu at = *c; u32 mine = (at.r[13] - 0x20) & ~7u; c->r[13] = mine - 0x20; who[t] = 1; run(c, CONSTRUCT, second, name, 0); run(c, INIT_INFO, mine, 0, 0);
    S.p[0].actor = first; S.p[1].actor = second; S.p[0].pad = pads[0]; S.p[1].pad = pads[1]; S.between = between; S.share = .5f; S.widen = 1; S.luigi = luigi != 0; S.on = 1;
    run(c, word(word(second) + INIT_SPECIAL), second, info, mine); who[t] = 0; *c = at; u32 s = trans(second); if (s) { float beside[3] = { rdf(s) + 100, rdf(s + 4), rdf(s + 8) }; put_at(1, beside); } k_log("two players: %08x and %08x", first, second);
}
// The game's files are kept in pools, and a table says which file goes where. Luigi's own pool is there only while he is the
// save's brother (Mario's only while he is), and the game takes the slot after its list of pools for one it does not find:
// nothing, or one that is gone. So the second brother's files go where the course's do, which has room for them (MAKE_HEAP).
static int same_name(u32 a, u32 b) { for (u32 i = 0; i < 64; i++) { u32 x = rd8(a + i); if (x != rd8(b + i)) return 0; if (!x) return 1; } return 0; }
static int pool_there(u32 list, u32 name) {
    u32 at = word(list), most = word(list + 4), first = word(list + 8), n = word(list + 12); if (!at || !most || n > most) return 1;
    for (u32 i = 0; i < n; i++) { u32 k = first + i; if (k >= most) k -= most; u32 pool = word(at + 4 * k), own = pool ? word(pool + 4) : 0; if (own && same_name(own, name)) return 1; }
    return 0;
}
void mods_map(void) { S.on = 0; }
void mods_start(void) { can = 1; for (u32 i = 0; i < sizeof rooms / sizeof *rooms; i++) if (rd32(rooms[i].at) != rooms[i].had) can = 0; if (can) for (u32 i = 0; i < sizeof rooms / sizeof *rooms; i++) wr32(rooms[i].at, 2 * rooms[i].had); else k_log("no room for two players: another version of the game"); }

int mods_hook(Cpu *c, int t, u32 pc) {
    if (skip[t] == pc) { skip[t] = 0; return 0; }
    switch (pc) {
    case 0x274638: camera(c); return 0;
    case 0x158CB8: case 0x324338: case 0x2CDD84: own_camera(c); return 0;
    case 0x1C5994: if (!set[S_TWO_SCREENS] && sreg(c, 3) < 3000) set_sreg(c, 3, 3000); return 0;
    case 0x176a98: if (set[S_TIMER]) c->r[0] = 0; return 0;
    case 0x176af0: { s32 n = c->r[0]; full_time = n <= 0 ? 0 : n > 999 ? 21978 : n * 22; return 0; }
    case 0x176aa4: if (set[S_TIMER] && full_time && valid(c->r[0] + 0x18) && (s32)rd32(c->r[0] + 0x18) < full_time) wr32(c->r[0] + 0x18, full_time); return 0;
    case 0x18fa50: if (set[S_INVINCIBLE] && touch.course) { u32 f = word(c->r[0] + 4); if (f) { wr32(f, rd32(f) & ~1u); wr32(f + 4, rd32(f + 4) & ~0x10u); } } return 0;
    case 0x31a1a8: rumble_death(0); return 0;
    case TAKE_LIFE: rumble_death(1); keep_life(); return 0;
    case REGISTER: registers(c, t); return 0;
    case MAKE_HEAP: if (set[S_COOP] && can && c->r[14] == COURSE_FILES) c->r[1] += 2 << 20; return 0;
    case MOVES: return movement(c, t);
    case CONTROL: case ATTACK: case MESSAGE: return of_player(c, t, pc);
    case ACTOR_MOVES: { u32 self = c->r[0]; if (!on(t) || asking[t] || who[t] || moving[t] || self == S.p[0].actor || self == S.p[1].actor) return 0; asking[t] = self; run_this(c, t, pc); asking[t] = 0; return 1; }
    case PLAYER: if (!on(t)) return 0; c->r[0] = meant(t); return 1;
    case PLAYER_POS: if (on(t) && S.frames && !who[t] && !moving[t] && !asking[t] && camera_asks(c->r[14])) { c->r[0] = S.between; return 1; } return 0;
    case GET_PAD: if (on(t) && who[t]) { c->r[0] = S.p[1].pad; return 1; } return 0;
    case WHICH_POOL: if (c->r[0] && !pool_there(c->r[4], c->r[0])) { static int told; if (!told++) k_log("the second player's files go with the course's"); c->r[0] = 0; } return 0;
    case IS_LUIGI: if (!who[t]) return 0; who[t] = 0; { u32 l = run(c, IS_LUIGI, 0, 0, 0); who[t] = 1; c->r[0] = !(l & 0xff); } return 1;
    }
    return 0;
}
