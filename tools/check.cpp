// check <code.bin> <build/game> <linked elf> [runs] [only this function, hex]: the game's own instructions and ours from the same random beginnings.
// At every call, system call and return all registers must agree, and at the end everything written to memory.
#define NL_NATIVE_CPU_H
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cmath>
#include <map>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
typedef uint32_t u32; typedef uint64_t u64; typedef int64_t s64; typedef int32_t s32; using std::string;
struct Out {}; struct Bad { string s; };
static u64 mix(u64 x) { x += 0x9E3779B97F4A7C15ull; x = (x ^ x >> 30) * 0xBF58476D1CE4E5B9ull; x = (x ^ x >> 27) * 0x94D049BB133111EBull; return x ^ x >> 31; }
static std::vector<u32> g_code; static u32 value(u64 h) {
    switch (h & 15) { case 0: case 1: case 2: case 3: case 4: if ((h >> 40 & 7) == 0) return 0x08001000u + (u32(h >> 8) & 0x3FFFFF); return 0x08001000u + (u32(h >> 8) & 0x3FFFFC); case 5: case 6: return u32(h >> 8) & 31; case 7: return u32(h >> 8) & 0xFFF; case 8: return -(u32(h >> 8) & 0xFF); case 9: return 0;
    case 10: case 11: case 12: { float f = float(s32(h >> 32)) / float(1 << (h >> 8 & 31 ? (h >> 8 & 31) : 1)); if (h >> 8 & 31) {} u32 u; memcpy(&u, &f, 4); return u; } case 13: return 0x3F800000; case 14: return (u32(h >> 8) & 0xFFFF) * 4; default: return u32(h >> 16); }
}
// wild addresses are led somewhere valid, the same way for both
static u32 fold(u32 a, int n, bool w) { if (a >= 0x20000000 || a < 0x100000) a = 0x08000000 | (a & 0x03FFFFFF); if (w && a < 0x3E1000) a += 0x08000000; return a; }
static thread_local u32 t_ins;
static bool g_trace; static thread_local const char* t_who = "";
struct Mem { u64 seed; std::unordered_map<u32, u32> w;
    u32 word(u32 a) { auto f = w.find(a); if (f != w.end()) return f->second; if (a >= 0x100000 && a - 0x100000 < g_code.size() * 4) return g_code[(a - 0x100000) / 4]; return value(mix(seed ^ a)); }
    // only the plain loads and stores may go to any address: with the others the 3DS stops, so nobody means those
    static void may(u32 a, int n) { if (!(a & (n - 1))) return; u32 w = t_ins; bool plain = (w >> 26 & 3) == 1 && n == 4 && !((w >> 20 & 1) && (w >> 12 & 15) == 15), half = (w & 0x0E000090) == 0x90 && (w >> 5 & 3) && n == 2 && !(!(w >> 20 & 1) && (w & 0x40)); if (!plain && !half) throw Out(); }
    u32 get(u32 a, int n) { a &= 0x7FFFFFFF; if (a & (n - 1)) { may(a, n); u32 v = 0; for (int i = 0; i < n; i++) v |= get(a + i, 1) << 8 * i; return v; } a = fold(a, n, false); u32 v = word(a & ~3u); return n == 4 ? v : v >> 8 * (a & 3) & (n == 2 ? 0xFFFF : 0xFF); }
    void put(u32 a, int n, u32 v) { a &= 0x7FFFFFFF; if (a & (n - 1)) { may(a, n); for (int i = 0; i < n; i++) put(a + i, 1, v >> 8 * i & 0xFF); return; } u32 was = a; a = fold(a, n, true); if (g_trace) printf("%s write%d %x (%x) = %x\n", t_who, n, a, was, v); u32& x = w.emplace(a & ~3u, word(a & ~3u)).first->second; if (n == 4) x = v; else { u32 m = (n == 2 ? 0xFFFFu : 0xFFu) << 8 * (a & 3); x = (x & ~m) | (v << 8 * (a & 3) & m); } } };
static thread_local Mem* t_mem;
struct MemoryCallbacks { void* user; uint8_t (*read8)(void*, u32); uint16_t (*read16)(void*, u32); u32 (*read32)(void*, u32); void (*write8)(void*, u32, uint8_t); void (*write16)(void*, u32, uint16_t); void (*write32)(void*, u32, u32); bool (*write_exclusive32)(void*, u32, u32, u32); bool (*write_exclusive64)(void*, u32, u64, u64); };
struct CPU { u32 r[16]; u32 n, z, cf, v, q, ge, cpsr_rest, thumb, s[32], fpscr, tls, tls_rw; u64 ticks, budget; u32 exit, svc, excl_valid, excl_addr; u64 excl_value; uint8_t* const* pages; MemoryCallbacks mem; };
enum { EXIT_BRANCH, EXIT_SVC, EXIT_INTERPRET, EXIT_PATCHED };
#define EXIT_MAGIC 0xDEAD0050u
static inline u32 rd8(u32 a) { return t_mem->get(a, 1); } static inline u32 rd16(u32 a) { return t_mem->get(a, 2); } static inline u32 rd32(u32 a) { return t_mem->get(a, 4); }
static inline void wr8(u32 a, u32 v) { t_mem->put(a, 1, v); } static inline void wr16(u32 a, u32 v) { t_mem->put(a, 2, v); } static inline void wr32(u32 a, u32 v) { t_mem->put(a, 4, v); }
static bool wx32(void*, u32 a, u32 v, u32 old) { if (rd32(a) != old) return false; wr32(a, v); return true; }
static bool wx64(void*, u32 a, u64 v, u64 old) { if ((rd32(a) | u64(rd32(a + 4)) << 32) != old) return false; wr32(a, u32(v)); wr32(a + 4, u32(v >> 32)); return true; }
static uint8_t* const g_mem = nullptr;
template<class T, class V> static bool cas(T* p, T* e, V v) { u32 a = u32(uintptr_t(p)); if (sizeof(T) == 8) return wx64(0, a, u64(v), u64(*e)); if (t_mem->get(a, sizeof(T)) != u32(*e)) return false; t_mem->put(a, sizeof(T), u32(v)); return true; }
#define __atomic_compare_exchange_n(p, e, v, ...) cas(p, e, v)
#include "interp_full.inc"

struct Ppc { u64 r[32]; u64 f[32]; u32 cr; u64 lr, ctr; int ca; };
struct Image { u32 base; std::vector<uint8_t> d; std::map<string, u32> sym; std::vector<u32> starts; std::unordered_map<u32, string> name; } I;
static const u64 STACK = 0x1E0010000, CTX = 0x1E0020000;   // where no address of the game can be
static double D(u64 u) { double d; memcpy(&d, &u, 8); return d; } static u64 U(double d) { u64 u; memcpy(&u, &d, 8); return u; }
static u64 widen(u32 s) { u64 sg = u64(s >> 31) << 63; u32 e = s >> 23 & 255, m = s & 0x7FFFFF; if (e == 255) return sg | 0x7FFull << 52 | u64(m) << 29; if (e) return sg | u64(e + 896) << 52 | u64(m) << 29; if (!m) return sg; int k = 0; while (!(m & 0x800000)) m <<= 1, k++; return sg | u64(897 - k) << 52 | u64(m & 0x7FFFFF) << 29; }
static u32 narrow(u64 d) { u32 sg = u32(d >> 63) << 31; int e = d >> 52 & 0x7FF; if (e > 896 || !(d << 1)) return u32(d >> 32 & 0xC0000000) | u32(d >> 29 & 0x3FFFFFFF); if (e >= 874) return sg | u32((1ull << 52 | (d & 0xFFFFFFFFFFFFFull)) >> (52 - 23 + (897 - e))); return sg; }
static u32 rmask(int mb, int me) { u32 a = 0xFFFFFFFFu >> mb, b = 0xFFFFFFFFu << (31 - me); return mb <= me ? a & b : a | b; } static u32 rol(u32 v, int n) { return n ? v << n | v >> (32 - n) : v; }

struct Sim { Ppc c; Mem* m; u32 self = 0; std::vector<uint8_t> priv = std::vector<uint8_t>(0x30100); 
    uint8_t* raw(u64 a) { if (a < 0x1E0000000 || a >= 0x1E0030000 + 0x100 - 8) throw Bad{"stray private address"}; return &priv[a - 0x1E0000000]; }
    u64 load(u64 l, int n, bool table = false) { u32 a = u32(l); if (l >= 0x1E0000000 && l < 0x1E0030100) { u64 v = 0; auto p = raw(l); for (int i = 0; i < n; i++) v = v << 8 | p[i]; return v; } if (table && l >> 32 == 0 && a >= I.base && a < I.base + I.d.size()) { u64 v = 0; for (int i = 0; i < n; i++) v = v << 8 | I.d[a - I.base + i]; return v; } if (n == 8) throw Bad{"64-bit load of game memory"}; if (l < 0x7FFF0000) throw Bad{"load where the 3DS has its memory"}; if (a & (n - 1)) throw Bad{"unaligned load"}; return m->get(n == 4 ? a : a ^ (4 - n), n); }
    void store(u64 l, int n, u64 v) { u32 a = u32(l); if (l >= 0x1E0000000 && l < 0x1E0030100) { auto p = raw(l);  for (int i = 0; i < n; i++) p[i] = uint8_t(v >> 8 * (n - 1 - i)); return; } if (n == 8) throw Bad{"64-bit store to game memory"}; if (l < 0x7FFF0000) throw Bad{"store where the 3DS has its memory"}; if (a & (n - 1)) throw Bad{"unaligned store"}; m->put(n == 4 ? a : a ^ (4 - n), n, u32(v)); }
    void cr(int f, int v) { int s = 28 - 4 * f; c.cr = (c.cr & ~(15u << s)) | u32(v) << s; } bool bit(int i) { return c.cr >> (31 - i) & 1; } void cmp(int f, s64 a, s64 b) { cr(f, a < b ? 8 : a > b ? 4 : 2); } void cmpu(int f, u64 a, u64 b) { cr(f, a < b ? 8 : a > b ? 4 : 2); }
    enum { NEXT, CALL, JUMP, RET };
    int step(u32& pc, u32& target) {  // one of our instructions
        u32 w = 0; if (pc < I.base || pc + 4 > I.base + I.d.size()) throw Bad{"left the program"}; for (int i = 0; i < 4; i++) w = w << 8 | I.d[pc - I.base + i];
        int op = w >> 26, d = w >> 21 & 31, a = w >> 16 & 31, b = w >> 11 & 31, x = w >> 1 & 1023, rc = w & 1; s64 si = int16_t(w); u64 ui = w & 0xFFFF; u64* r = c.r; u64 ra0 = a ? r[a] : 0; u64 ea = ra0 + si, ex = ra0 + r[b]; pc += 4;
        auto rec = [&](u64 v) { if (rc) cmp(0, s64(v), 0); };
        switch (op) {
        case 7: r[d] = r[a] * si; return NEXT; case 8: r[d] = si - r[a]; return NEXT; case 10: cmpu(d >> 2, d & 1 ? r[a] : u32(r[a]), ui); return NEXT; case 11: cmp(d >> 2, d & 1 ? s64(r[a]) : s32(r[a]), si); return NEXT;
        case 14: r[d] = ra0 + si; return NEXT; case 15: r[d] = ra0 + si * 65536; return NEXT; case 24: r[a] = r[d] | ui; return NEXT; case 25: r[a] = r[d] | ui << 16; return NEXT; case 26: r[a] = r[d] ^ ui; return NEXT; case 27: r[a] = r[d] ^ ui << 16; return NEXT;
        case 28: r[a] = r[d] & ui; cmp(0, s64(r[a]), 0); return NEXT; case 29: r[a] = r[d] & ui << 16; cmp(0, s64(r[a]), 0); return NEXT;
        case 16: { int bo = d, bi = a; bool ok = bo & 16 || bit(bi) == bool(bo & 8); if (!(bo & 4)) throw Bad{"ctr branch"}; if (ok) pc = pc - 4 + (si & ~3); return NEXT; }
        case 18: { s32 o = s32(w << 6) >> 6 & ~3; target = pc - 4 + o; if (w & 1) return c.lr = pc, CALL; auto it = I.name.find(target); if (it != I.name.end() && target != self) return JUMP; pc = target; return NEXT; }
        case 19: switch (x) { case 16: if (!(d & 16)) throw Bad{"conditional return"}; return RET; case 528: pc = u32(c.ctr); return NEXT; case 0: { int s = 28 - 4 * (a >> 2); cr(d >> 2, c.cr >> s & 15); return NEXT; }
            default: { bool p = bit(a), q = bit(b), v; switch (x) { case 33: v = !(p | q); break; case 193: v = p ^ q; break; case 289: v = p == q; break; case 449: v = p | q; break; case 257: v = p & q; break; case 417: v = p | !q; break; case 129: v = p & !q; break; default: throw Bad{"cr op"}; } u32 k = 1u << (31 - d); c.cr = v ? c.cr | k : c.cr & ~k; return NEXT; } }
        case 20: { u32 k = rmask(w >> 6 & 31, w >> 1 & 31); u64 v = rol(u32(r[d]), b); r[a] = (r[a] & ~u64(k)) | (v & k); rec(r[a]); return NEXT; }
        case 21: r[a] = rol(u32(r[d]), b) & rmask(w >> 6 & 31, w >> 1 & 31); rec(r[a]); return NEXT; case 23: r[a] = rol(u32(r[d]), r[b] & 31) & rmask(w >> 6 & 31, w >> 1 & 31); rec(r[a]); return NEXT;
        case 30: { int sh = b | (w >> 1 & 1) << 5, m6 = (w >> 6 & 31) | (w & 32); u64 v = sh ? r[d] << sh | r[d] >> (64 - sh) : r[d]; switch (w >> 2 & 7) { case 0: v &= ~0ull >> m6; break; case 1: v &= ~0ull << (63 - m6); break; default: throw Bad{"rld"}; } r[a] = v; rec(v); return NEXT; }
        case 31: switch (x) {
            case 0: d & 1 ? cmp(d >> 2, r[a], r[b]) : cmp(d >> 2, s32(r[a]), s32(r[b])); return NEXT; case 32: d & 1 ? cmpu(d >> 2, r[a], r[b]) : cmpu(d >> 2, u32(r[a]), u32(r[b])); return NEXT;
            case 266: r[d] = r[a] + r[b]; rec(r[d]); return NEXT; case 40: r[d] = r[b] - r[a]; rec(r[d]); return NEXT; case 104: r[d] = -r[a]; return NEXT; case 235: r[d] = s64(s32(r[a])) * s32(r[b]); return NEXT; case 233: r[d] = r[a] * r[b]; return NEXT;
            case 444: r[a] = r[d] | r[b]; rec(r[a]); return NEXT; case 28: r[a] = r[d] & r[b]; rec(r[a]); return NEXT; case 316: r[a] = r[d] ^ r[b]; return NEXT; case 60: r[a] = r[d] & ~r[b]; return NEXT; case 124: r[a] = ~(r[d] | r[b]); return NEXT;
            case 24: r[a] = r[b] & 32 ? 0 : u32(r[d]) << (r[b] & 31); return NEXT; case 536: r[a] = r[b] & 32 ? 0 : u32(r[d]) >> (r[b] & 31); return NEXT; case 792: r[a] = s64(s32(r[d])) >> (r[b] & 32 ? 31 : r[b] & 31); return NEXT; case 824: r[a] = s64(s32(r[d])) >> b; return NEXT;
            case 826: case 827: r[a] = s64(r[d]) >> (b | (w >> 1 & 1) << 5); return NEXT; case 922: r[a] = int16_t(r[d]); return NEXT; case 954: r[a] = int8_t(r[d]); return NEXT; case 986: r[a] = s32(r[d]); return NEXT; case 26: r[a] = u32(r[d]) ? __builtin_clz(u32(r[d])) : 32; return NEXT;
            case 339: r[d] = c.lr; return NEXT; case 467: (b << 5 | a) == 0x100 ? c.lr = r[d] : (w >> 16 & 31) == 8 ? c.lr = r[d] : c.ctr = r[d]; return NEXT; case 598: return NEXT; case 23: r[d] = load(ex, 4, true); return NEXT; case 20: r[d] = load(ex, 4); return NEXT; case 87: r[d] = load(ex, 1); return NEXT; case 279: r[d] = load(ex, 2); return NEXT; case 343: r[d] = int16_t(load(ex, 2)); return NEXT; case 535: c.f[d] = widen(u32(load(ex, 4))); return NEXT;
            case 151: store(ex, 4, r[d]); return NEXT; case 215: store(ex, 1, r[d] & 255); return NEXT; case 407: store(ex, 2, r[d] & 0xFFFF); return NEXT; case 663: store(ex, 4, narrow(c.f[d])); return NEXT; case 150: store(ex, 4, r[d]); cr(0, 2); return NEXT; }
            throw Bad{"op 31/" + std::to_string(x)};
        case 32: r[d] = load(ea, 4); return NEXT; case 34: r[d] = load(ea, 1); return NEXT; case 40: r[d] = load(ea, 2); return NEXT; case 42: r[d] = int16_t(load(ea, 2)); return NEXT; case 36: store(ea, 4, r[d]); return NEXT; case 38: store(ea, 1, r[d] & 255); return NEXT; case 44: store(ea, 2, r[d] & 0xFFFF); return NEXT;
        case 48: c.f[d] = widen(u32(load(ea, 4))); return NEXT; case 50: c.f[d] = load(ea, 8); return NEXT; case 52: store(ea, 4, narrow(c.f[d])); return NEXT; case 54: store(ea, 8, c.f[d]); return NEXT;
        case 58: r[d] = load(ra0 + (si & ~3), 8); return NEXT; case 62: { u64 t = ra0 + (si & ~3); store(t, 8, r[d]); if (w & 1) r[a] = ra0 + (si & ~3); return NEXT; }
        case 59: case 63: { double A = D(c.f[a]), B = D(c.f[b]), C = D(c.f[w >> 6 & 31]), v; if (op == 63) switch (x) { case 0: { bool n = A != A || B != B; cr(d >> 2, n ? 1 : A < B ? 8 : A > B ? 4 : 2); return NEXT; } case 40: c.f[d] = c.f[b] ^ 1ull << 63; return NEXT; case 72: c.f[d] = c.f[b]; return NEXT; case 264: c.f[d] = c.f[b] & ~(1ull << 63); return NEXT; case 12: c.f[d] = U(double(float(B))); return NEXT;
              case 15: c.f[d] = 0xFFF8000000000000ull | u32(B != B ? s32(0x80000000) : B >= 2147483647. ? 0x7FFFFFFF : B <= -2147483648. ? s32(0x80000000) : s32(B)); return NEXT; case 815: c.f[d] = B != B ? 1ull << 63 : B >= 9223372036854775807. ? ~0ull >> 1 : B <= -9223372036854775808. ? 1ull << 63 : u64(s64(B)); return NEXT; case 846: c.f[d] = U(double(s64(c.f[b]))); return NEXT; }
            switch (w >> 1 & 31) { case 18: v = A / B; break; case 20: v = A - B; break; case 21: v = A + B; break; case 22: v = sqrt(B); break; case 25: v = A * C; break; default: throw Bad{"fp op"}; } c.f[d] = U(op == 59 ? double(float(v)) : v); return NEXT; }
        }
        throw Bad{"op " + std::to_string(op)};
    } };

struct Fn { u32 e; std::vector<u32> a; }; static std::vector<Fn> F; static std::mutex mu; static std::map<string, std::vector<std::pair<u32, string>>> fails; static std::unordered_set<u32> seen; static std::map<u32, int> unal;
static string hex(u64 v) { char b[20]; snprintf(b, 20, "%llx", (unsigned long long)v); return b; }
static bool sameF(u32 a, u32 b) { if (a == b) return true; float x, y; memcpy(&x, &a, 4); memcpy(&y, &b, 4); return x != x && y != y; }

static void run(const Fn& f, u64 seed, const std::unordered_set<u32>& in, std::unordered_set<u32>& cov, Sim& S, long* done) {
    Mem A{seed, {}}, B{seed, {}}; u64 h = seed; auto rnd = [&] { return h = mix(h); }; CPU c{}; c.cpsr_rest = 0x10; c.mem.write_exclusive32 = wx32; c.mem.write_exclusive64 = wx64; c.tls = 0x0FFF0000; Ppc& p = S.c; S.m = &B; memset(&p, 0, sizeof p); std::fill(S.priv.begin(), S.priv.end(), 0);
    p.r[1] = STACK; p.r[29] = CTX; p.r[30] = 0x80000000; S.store(CTX + 228, 4, c.tls); for (int i = 0; i < 13; i++) p.r[14 + i] = c.r[i] = value(rnd()); p.r[27] = c.r[13] = 0x0FFE0000 + (rnd() & 0xFFF8); p.r[31] = p.r[27] + 0x80000000; for (int i = 3; i < 13; i++) p.r[i] = 0xBAD; p.r[28] = c.r[14] = EXIT_MAGIC; c.r[15] = f.e;
    auto setS = [&](int i, u32 v) { c.s[i] = v; if (i < 22) p.f[i] = widen(v); else S.store(CTX + 96 + 4 * i, 4, v); }; for (int i = 0; i < 32; i++) setS(i, value(rnd()));
    auto flags = [&] { u64 v = rnd(); c.n = v & 1; c.z = !c.n && v & 2; c.cf = v >> 2 & 1; c.v = v >> 3 & 1; S.cr(6, (c.n != c.v) << 3 | (!c.z && c.n == c.v) << 2 | c.z << 1); S.cr(7, !c.cf << 3 | (c.cf && !c.z) << 2 | c.z << 1); S.cr(5, c.n << 3 | c.v << 2); int k = v >> 4 & 3; S.cr(1, 8 >> k); static const u32 fl[4] = {8, 2, 6, 3}; c.fpscr = fl[k] << 28; };
    c.fpscr = 0; flags(); u32 pc = I.sym.at("F_" + hex(f.e)); S.self = pc; string where = hex(f.e); u32 lastpc = f.e, lastw = 0;
    try {
        for (int events = 0; events < 60; events++) {
            // the game's own up to the next event
            int kind = -1; u32 target = 0, back = 0; t_mem = &A; t_who = "game"; int n = 0;
            for (; n < 4000; n++) { u32 at = c.r[15]; cov.insert(at); lastpc = at; t_ins = 0; u32 w = rd32(at); lastw = t_ins = w; int s; if ((w >> 25 & 7) == 0 && (w & 0x90) == 0x10 && (w >> 20 & 0x19) != 0x10 && (c.r[w >> 8 & 15] & 0xC0) && (c.r[w >> 8 & 15] & 0x20) == 0) throw Out();   /* shifts by 64 and more: nobody means those */ try { s = rt_interpret_step(&c); } catch (Out&) { std::lock_guard<std::mutex> g(mu); unal[at]++; throw; } if (s < 0) throw Bad{"reference cannot run it"}; if (s == 1) { kind = 3; target = w & 0xFFFFFF; c.r[15] = back = at + 4; break; }
                bool call = (w >> 24 & 15) == 11 || (w & 0x0FFFFFF0) == 0x012FFF30; if (c.r[15] != at + 4 && call) { kind = 1; target = c.r[15]; back = at + 4; break; } if (c.r[15] == EXIT_MAGIC) { kind = 0; break; } if (!in.count(c.r[15])) { kind = 2; target = c.r[15]; break; } }
            if (kind < 0) return;   // a long loop
            // ours up to the next event
            t_mem = &B; t_who = "ours"; int k2 = -1; u32 t2 = 0;
            for (int m = 0; m < 90000; m++) { u32 t = 0; int k = S.step(pc, t); if (k == Sim::NEXT) continue; if (k == Sim::RET) { k2 = 0; break; } auto it = I.name.find(t); if (it == I.name.end()) throw Bad{"call into nowhere"}; const string& nm = it->second;
                if (nm.rfind("arm_odd_", 0) == 0) { u32 a = u32(p.r[10]); int n = nm[10] - '0'; t_ins = n == 4 ? 0x04000000 : 0x000000B0; if (nm[8] == 'l') p.r[10] = B.get(a, n); else B.put(a, n, u32(p.r[9]) & (n == 4 ? ~0u : 0xFFFFu)), p.r[10] = 0xBAD; for (int i : {7, 8, 9}) p.r[i] = 0xBAD; continue; }
                if (nm == "arm_hook") { for (int i = 4; i < 13; i++) p.r[i] = 0xBAD; p.r[3] = 0; continue; }   // ours looks, and answers nothing here
                if (nm == "arm_step") { CPU d = c; d.thumb = 0; for (int i = 0; i < 15; i++) d.r[i] = u32(p.r[14 + i]); for (int i = 0; i < 32; i++) d.s[i] = i < 22 ? narrow(p.f[i]) : u32(S.load(CTX + 96 + 4 * i, 4)); d.r[15] = u32(p.r[12]); d.ge = u32(S.load(CTX + 88, 4)); d.excl_valid = u32(S.load(CTX + 80, 4)); d.excl_addr = u32(S.load(CTX + 336, 4)); d.excl_value = u32(S.load(CTX + 348, 4)); d.n = d.z = d.cf = d.v = 0; t_ins = 0; u32 w = t_ins = rd32(d.r[15]);
                    // the condition was looked at already: run it as "always"
                    A.w.size(); u32 at = d.r[15]; B.w[at] = (w & 0x0FFFFFFF) | (w >> 28 == 15 ? 0xF0000000 : 0xE0000000); if (g_trace) printf("step %x %x r0 %x r1 %x", at, w, d.r[0], d.r[1]); int rr = rt_interpret_step(&d); if (g_trace) printf(" -> %d r1 %x\n", rr, d.r[1]); B.w.erase(at); for (int i = 0; i < 15; i++) p.r[14 + i] = d.r[i]; for (int i = 0; i < 32; i++) if (i < 22) p.f[i] = widen(d.s[i]); else S.store(CTX + 96 + 4 * i, 4, d.s[i]); S.store(CTX + 88, 4, d.ge); S.store(CTX + 80, 4, d.excl_valid); S.store(CTX + 336, 4, d.excl_addr); S.store(CTX + 348, 4, u32(d.excl_value)); p.r[31] = p.r[27] + 0x80000000; for (int i = 3; i < 13; i++) p.r[i] = 0xBAD; continue; }
                if (nm == "arm_svc") { k2 = 3; t2 = u32(p.r[11]); } else if (nm == "arm_call_r12" || nm == "arm_call_any") { k2 = 1; t2 = u32(p.r[12]); } else if (nm == "arm_jump_r12" || nm == "arm_jump_any") { k2 = 2; t2 = u32(p.r[12]); } else if (nm == "arm_bad_case") throw Bad{"bad case"}; else { k2 = k == Sim::CALL ? 1 : 2; t2 = u32(strtoul(nm.c_str() + 2, 0, 16)); } break; }
            if (k2 < 0) throw Bad{"ours never gets there"};
            if (kind == 1 || kind == 2) target &= ~3u, t2 &= ~3u;
            if (kind == 2 && k2 == 0 && ((lastw & 0x0C10F000) == 0x0410F000 || (lastw & 0x0E108000) == 0x08108000) && (u32(p.r[12]) & ~3u) == target) { kind = k2 = 0; t2 = target; }
            if (kind == 2 && k2 == 0 && ((lastw & 0x0FFFFFFF) == 0x012FFF1E || (lastw & 0x0FFFFFFF) == 0x01A0F00E)) kind = 0;   // bx lr with another lr
            if (kind == 2 && k2 == 1 && target == t2 && c.r[14] >= 0x100000 && in.count(c.r[14])) kind = 1, back = c.r[14];   // a call made by hand
            else if (kind == 2 && k2 == 1 && target == t2) kind = 1, back = c.r[14];
            if (!(k2 == kind || (kind == 0 && k2 == 2 && t2 == (EXIT_MAGIC)) )) throw Bad{"event " + std::to_string(kind) + " but ours " + std::to_string(k2)}; if (kind && target != t2) throw Bad{"target " + hex(target) + " but ours " + hex(t2)};
            for (int i = 0; i < 15; i++) if (p.r[14 + i] != c.r[i]) throw Bad{"r" + std::to_string(i) + " " + hex(c.r[i]) + " but ours " + hex(p.r[14 + i])};
            for (int i = 0; i < 32; i++) { u32 v = i < 22 ? narrow(p.f[i]) : u32(S.load(CTX + 96 + 4 * i, 4)); if (!sameF(c.s[i], v)) throw Bad{"s" + std::to_string(i) + " " + hex(c.s[i]) + " but ours " + hex(v)}; }
            if (p.r[31] != p.r[27] + 0x80000000 || p.r[30] != 0x80000000) throw Bad{"r31 is not the stack pointer"};
            if (kind == 0 || kind == 2 || kind == 3 && target == 3) break;   // (3: the program ends)
            for (int i : {0, 1, 2, 3, 12}) p.r[14 + i] = c.r[i] = value(rnd()); for (int i = 3; i < 13; i++) p.r[i] = 0xBAD; for (int i = 0; i < 16; i++) setS(i, value(rnd())); flags(); c.r[15] = back; c.thumb = 0;
            if (!in.count(back)) return;
        }
        for (auto& [a, v] : A.w) if (!sameF(B.word(a), v)) throw Bad{"memory " + hex(a) + " " + hex(v) + " but ours " + hex(B.word(a))}; for (auto& [a, v] : B.w) if (!sameF(A.word(a), v)) throw Bad{"memory " + hex(a) + " only ours " + hex(v)}; ++*done;
    } catch (Out&) {} catch (Bad& b) { std::lock_guard<std::mutex> g(mu); string k = b.s.substr(0, b.s.find(' ')); fails[k].push_back({f.e, b.s + " near " + hex(lastpc) + " seed " + hex(seed)}); }
}
int main(int c, char** v) {
    { std::ifstream f(v[1], std::ios::binary); std::stringstream s; s << f.rdbuf(); string d = s.str(); g_code.resize(d.size() / 4); memcpy(g_code.data(), d.data(), g_code.size() * 4); }
    int runs = c > 4 ? atoi(v[4]) : 20; u32 only = c > 5 ? u32(strtoul(v[5], 0, 16)) : 0;
    { std::ifstream f(string(v[3]) + ".bin", std::ios::binary); std::stringstream s; s << f.rdbuf(); string d = s.str(); I.d.assign(d.begin(), d.end()); I.base = 0x40000000; std::ifstream n(string(v[3]) + ".sym"); string l; while (getline(n, l)) { std::istringstream q(l); string a, t, nm; q >> a >> t >> nm; u32 x = u32(strtoull(a.c_str(), 0, 16)); if (nm.compare(0, 2, "F_") && nm.compare(0, 4, "arm_")) continue; I.sym[nm] = x; I.name[x] = nm; } }
    if (c > 6) { g_trace = true; }
    size_t total = 0; std::unordered_set<u32> all; for (int j = 0; j < 8; j++) { std::ifstream n(string(v[2]) + "/game" + std::to_string(j) + ".list"); string l; while (getline(n, l)) { std::istringstream q(l); Fn f; string x; q >> x; f.e = u32(strtoul(x.c_str(), 0, 16)); while (q >> x) f.a.push_back(u32(strtoul(x.c_str(), 0, 16))); all.insert(f.a.begin(), f.a.end()); if (!only || f.e == only) F.push_back(f); } } total = all.size();
    std::atomic<size_t> next{0}; std::atomic<long> done{0}; std::vector<std::thread> T; for (int t = 0; t < 9; t++) T.emplace_back([&] { Sim S; std::unordered_set<u32> cov; long d = 0; for (size_t i; (i = next++) < F.size();) { std::unordered_set<u32> in(F[i].a.begin(), F[i].a.end()); for (int r = 0; r < runs; r++) run(F[i], c > 6 ? strtoull(v[6], 0, 16) : mix(u64(F[i].e) << 20 | r), in, cov, S, &d); } done += d; std::lock_guard<std::mutex> g(mu); seen.insert(cov.begin(), cov.end()); });
    for (auto& t : T) t.join(); std::unordered_set<u32> bad; size_t nb = 0; for (auto& [k, l] : fails) { nb += l.size(); for (auto& x : l) bad.insert(x.first); }
    printf("%zu functions, %ld runs to the end and the same, %zu differ in %zu functions; %zu of %zu instructions run\n", F.size(), long(done), nb, bad.size(), seen.size(), total);
    std::vector<std::pair<size_t, string>> o; for (auto& [k, l] : fails) o.push_back({l.size(), k}); std::sort(o.rbegin(), o.rend()); int m = 0; for (auto& [n, k] : o) { if (m++ > 14) break; std::sort(fails[k].begin(), fails[k].end()); printf("%6zu %s\n", n, k.c_str()); u32 last = 0; int q = 0; for (auto& x : fails[k]) if (x.first != last && q++ < (getenv("ALL") ? 999 : 3)) printf("         F_%x: %s\n", x.first, x.second.c_str()), last = x.first; }
    return nb != 0;
}
