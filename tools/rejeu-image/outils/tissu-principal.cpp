// tissu <frame_dir> <tissu.txt> : chaque calcul de tissu, comparé au résultat du Mac dans la capture
#include "tissu.h"
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <sys/mman.h>
uvec4 bloc_plat[4096], bloc_bases[14], bloc_tailles[14];
const uvec4 *bloc_ubo4, *bloc_ubo5;
uint shared_mem_u32[1024];
Memoire ssbo[16];
int ici_, sens = 1, l1;
std::unordered_map<uint32_t*, uint32_t> cache_l1[2];
size_t lectures, perimees, tours;
bool votes[1024];
ucontext_t maitre;
std::vector<Fibre> fibres;
void Ceder() { const int i = ici_; swapcontext(&fibres[i].c, &maitre); ici_ = i; }
struct Rec { uint32_t kind, pass, size; uint64_t addr; size_t at; };
constexpr uint64_t base = 0x1000000000ull, etendue = 0x200000000ull;
int main(int, char** a) {
    std::ifstream f(std::string(a[1]) + "/flux.bin", std::ios::binary);
    std::string flux((std::istreambuf_iterator<char>(f)), {});
    std::vector<Rec> recs;
    for (size_t i = 0; i + 32 <= flux.size();) { uint32_t h[8]; memcpy(h, &flux[i], 32); recs.push_back({h[1], h[2], h[3], h[4] | (uint64_t)h[5] << 32, i + 32}); i += 32 + h[3]; }
    uint8_t* mem = (uint8_t*)mmap(nullptr, etendue, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    std::ifstream t(a[2]);
    std::string ligne;
    size_t suivant = 0;
    static uint32_t zero[64];
    while (std::getline(t, ligne)) {
        std::istringstream s(ligne);
        uint32_t passe, etage, nb, n;
        s >> passe >> etage >> nb;
        struct Buf { uint64_t ad; uint32_t n, fente_taille, sorte, fente, ecrit; };
        std::vector<Buf> b(nb);
        for (auto& x : b) s >> x.ad >> x.n >> x.fente_taille >> x.sorte >> x.fente >> x.ecrit;
        s >> n;
        for (uint32_t i = 0; i < n; i++) s >> (&bloc_plat[i / 4].x)[i % 4];
        for (; suivant < recs.size(); suivant++) { const Rec& r = recs[suivant]; if (r.kind == 3) continue; if (r.pass > passe || (r.pass == passe && r.kind == 2)) break; memcpy(mem + (r.addr - base), &flux[r.at], r.size); }
        std::map<int, std::vector<uint8_t>> avant, juste;
        for (uint32_t i = 0; i < nb; i++) if (b[i].ecrit && b[i].ad) {
            uint8_t* p = mem + (b[i].ad - base);
            avant[i].assign(p, p + b[i].n), juste[i] = avant[i];
            for (auto& r : recs) if (r.kind == 2 && r.pass == passe) { const uint64_t x = std::max(r.addr, b[i].ad), y = std::min(r.addr + r.size, b[i].ad + b[i].n); if (x < y) memcpy(&juste[i][x - b[i].ad], &flux[r.at + (x - r.addr)], y - x); }
        }
        std::map<int, std::vector<uint8_t>> reference;
        for (int essai = 0; essai < 3; essai++) { // ordre croissant, ordre décroissant, cache L1 périmé
            sens = essai == 1 ? -1 : 1, l1 = essai == 2;
            for (auto& [i, v] : avant) memcpy(mem + (b[i].ad - base), v.data(), v.size());
            for (int i = 0; i < 16; i++) ssbo[i].p = zero;
            for (uint32_t i = 0; i < nb; i++) {
                (&bloc_tailles[b[i].fente_taille / 4].x)[b[i].fente_taille % 4] = std::max(b[i].n, 4u);
                (&bloc_bases[i / 4].x)[i % 4] = 0;
                if (!b[i].ad) continue;
                if (b[i].sorte == 2) { (b[i].fente == 4 ? bloc_ubo4 : bloc_ubo5) = (const uvec4*)(mem + ((b[i].ad - base) & ~255ull)); (&bloc_bases[i / 4].x)[i % 4] = (b[i].ad & 255) >> 2; }
                else if (i < 15) ssbo[i].p = (uint32_t*)(mem + ((b[i].ad - base) & ~15ull)), (&bloc_bases[i / 4].x)[i % 4] = (b[i].ad & 15) >> 2;
                else (&bloc_bases[i / 4].x)[i % 4] = (uint32_t)((b[i].ad - base) >> 2);
            }
            ssbo[15].p = (uint32_t*)mem;
            memset(shared_mem_u32, 0, sizeof shared_mem_u32);
            cache_l1[0].clear(), cache_l1[1].clear(), lectures = perimees = 0;
            Lancer(etage);
            float pire = 0; int ou = -1; size_t hors = 0, total = 0; bool pareil = true;
            for (auto& [i, v] : juste) {
                const uint8_t* p = mem + (b[i].ad - base);
                if (!essai) reference[i].assign(p, p + v.size());
                else pareil &= !memcmp(reference[i].data(), p, v.size());
                for (size_t k = 0; k + 4 <= v.size(); k += 4) {
                    float x, y; memcpy(&x, p + k, 4); memcpy(&y, &v[k], 4);
                    if (!(fabsf(y) < 1e5f) || (y != 0 && fabsf(y) < 1e-6f)) continue;
                    total++;
                    const float e = fabsf(x - y);
                    if (!(e <= 0.02f)) hors++;
                    if (!(e <= pire)) pire = e, ou = i;
                }
            }
            printf("passe %u étage %u %-22s : pire écart au Mac %g (tampon %d), %zu/%zu valeurs à plus de 0,02 ; %zu barrières, %.1f lectures par invocation%s%s\n", passe, etage, essai == 0 ? "ordre croissant" : essai == 1 ? "ordre décroissant" : "cache L1 non invalidé", pire, ou, hors, total, tours, (double)lectures / fibres.size(), essai == 1 ? pareil ? ", même résultat" : ", RÉSULTAT DIFFÉRENT" : "", essai == 2 ? (", " + std::to_string(perimees) + " lectures périmées").c_str() : "");
        }
        for (auto& [i, v] : juste) memcpy(mem + (b[i].ad - base), v.data(), v.size());
    }
}
