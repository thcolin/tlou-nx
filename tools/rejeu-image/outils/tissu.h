// Exécute un compute shader GLSL traduit en C++ : une fibre par invocation, un groupe de 32 par warp.
// Sert à comparer le tissu traduit au résultat du Mac, et à simuler un cache L1 qui garde des valeurs périmées.
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <ucontext.h>
#include <algorithm>
#include <cstdio>
#include <unordered_map>
#include <vector>
typedef uint32_t uint;
struct fl { float v; fl() : v(0) {} fl(double x) : v((float)x) {} explicit fl(uint x) : v((float)x) {} explicit fl(int x) : v((float)x) {} explicit fl(bool x) : v(x) {} explicit operator uint() const { return v > 0 ? (uint)v : 0; } explicit operator int() const { return (int)v; } };
static inline fl B(float x) { fl r; r.v = x; return r; }
static inline float Z(float x) { return fabsf(x) < 1.17549435e-38f ? copysignf(0, x) : x; }
static inline fl operator+(fl a, fl b) { return B(Z(Z(a.v) + Z(b.v))); }
static inline fl operator-(fl a, fl b) { return B(Z(Z(a.v) - Z(b.v))); }
static inline fl operator-(fl a) { return B(-a.v); }
static inline fl operator*(fl a, fl b) { a.v = Z(a.v), b.v = Z(b.v); return B(a.v == 0 || b.v == 0 ? 0 : Z(a.v * b.v)); } // FMZ
static inline fl operator/(fl a, fl b) { return B(Z(Z(a.v) / Z(b.v))); }
#define CMP(o) static inline bool operator o(fl a, fl b) { return Z(a.v) o Z(b.v); }
CMP(<) CMP(>) CMP(<=) CMP(>=) CMP(==) CMP(!=)
struct uvec2 { uint x, y; uvec2(uint a = 0, uint b = 0) : x(a), y(b) {} };
struct uvec3 { uint x, y, z; uvec3(uint a = 0, uint b = 0, uint c = 0) : x(a), y(b), z(c) {} };
struct uvec4 { uint x, y, z, w; uvec4(uint a = 0, uint b = 0, uint c = 0, uint d = 0) : x(a), y(b), z(c), w(d) {} uint operator[](uint i) const { return (&x)[i & 3]; } };
static inline fl uintBitsToFloat(uint u) { fl r; memcpy(&r.v, &u, 4); return r; }
static inline uint floatBitsToUint(fl f) { uint u; memcpy(&u, &f.v, 4); return u; }
static inline fl min(fl a, fl b) { return B(fminf(a.v, b.v)); }
static inline fl max(fl a, fl b) { return B(fmaxf(a.v, b.v)); }
static inline uint min(uint a, uint b) { return a < b ? a : b; }
static inline uint max(uint a, uint b) { return a > b ? a : b; }
static inline int min(int a, int b) { return a < b ? a : b; }
static inline int max(int a, int b) { return a > b ? a : b; }
static inline fl clamp(fl a, fl b, fl c) { return min(max(a, b), c); }
static inline fl inversesqrt(fl a) { return B(1 / sqrtf(Z(a.v))); }
static inline fl sqrt(fl a) { return B(sqrtf(Z(a.v))); }
static inline fl abs(fl a) { return B(fabsf(a.v)); }
static inline fl log2(fl a) { return B(log2f(a.v)); }
static inline fl exp2(fl a) { return B(exp2f(a.v)); }
static inline uint bitfieldExtract(uint v, int o, int n) { return n ? v >> o & (n == 32 ? ~0u : (1u << n) - 1) : 0; }
static inline uint64_t packUint2x32(uvec2 v) { return v.x | (uint64_t)v.y << 32; }
static inline uvec2 unpackUint2x32(uint64_t v) { return {(uint)v, (uint)(v >> 32)}; }
extern uvec4 bloc_plat[4096], bloc_bases[14], bloc_tailles[14];
extern const uvec4 *bloc_ubo4, *bloc_ubo5;
extern uint shared_mem_u32[1024];
struct Memoire { uint32_t* p; };
extern Memoire ssbo[16];
extern int ici_, sens, l1;                       // l1 : les tampons sans « coherent » passent par un cache par moitié de warps, jamais invalidé
extern std::unordered_map<uint32_t*, uint32_t> cache_l1[2];
extern size_t lectures, perimees;
void Ceder();
extern bool votes[1024];
template <int N, bool L1> struct Tampon {
    struct Ref { uint32_t* p; operator uint() const { lectures++; if (L1 && l1) { auto [it, neuf] = cache_l1[ici_ >> 5 & 1].insert({p, *p}); if (!neuf && it->second != *p) perimees++; return it->second; } return *p; }
        void operator=(uint v) { *p = v; if (L1 && l1) { auto& c = cache_l1[ici_ >> 5 & 1]; auto it = c.find(p); if (it != c.end()) it->second = v; } } void operator=(const Ref& r) { *this = (uint)r; } };
    struct D { Ref operator[](uint i) { return {ssbo[N].p + i}; } } data;
};
struct Invocation {
    uvec3 gl_LocalInvocationID, gl_WorkGroupID, gl_GlobalInvocationID;
    uint gl_LocalInvocationIndex = 0;
    static void barrier() { Ceder(); }
    static void memoryBarrierShared() {}
    static void groupMemoryBarrier() {}
    static uint ballot(bool v) { const int i = ici_; votes[i] = v; Ceder(); uint r = 0; for (int k = 0; k < 32; k++) r |= (uint)votes[(i & ~31) + k] << k; Ceder(); return r; }
    static bool subgroupAny(bool v) { return ballot(v) != 0; }
};
struct Fibre { ucontext_t c; std::vector<char> pile; bool fini; };
extern ucontext_t maitre;
extern std::vector<Fibre> fibres;
extern size_t tours;
template <class E> void Entree() { E* e = new E; const int i = ici_; e->gl_LocalInvocationIndex = i; e->gl_LocalInvocationID = e->gl_GlobalInvocationID = uvec3(i); e->main_(); delete e; fibres[i].fini = true; swapcontext(&fibres[i].c, &maitre); }
template <class E> void Groupe(int n, int) {
    fibres.assign(n, {});
    for (int i = 0; i < n; i++) { auto& f = fibres[i]; f.pile.resize(1 << 17); getcontext(&f.c); f.c.uc_stack.ss_sp = f.pile.data(); f.c.uc_stack.ss_size = f.pile.size(); f.c.uc_link = &maitre; makecontext(&f.c, (void (*)())Entree<E>, 0); }
    tours = 0;
    for (bool reste = true; reste; tours++) { reste = false; for (int k = 0; k < n; k++) { const int i = sens > 0 ? k : n - 1 - k; if (fibres[i].fini) continue; ici_ = i; swapcontext(&maitre, &fibres[i].c); reste |= !fibres[i].fini; } }
}
void Lancer(int etage);
