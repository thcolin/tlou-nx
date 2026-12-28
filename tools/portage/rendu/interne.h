// Ce que les fichiers de la bibliothèque partagent. Tout tourne sur le fil de rendu, sauf la fin des envois (file.cpp).
#pragma once
#include <switch.h>
#include <deko3d.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "../rendu.h"
#include "commun/etage.h"
#include "prive.h"

struct Reglage { const char* nom; int valeur; };
enum { R_ECHELLE, R_TISSU, R_OMBRES, R_AO, R_EFFETS, R_LISSER, R_AGRANDIR, R_COMPRESSION, R_TEXTURES_MIO, R_CACHE_CPU, R_BARRIERES, R_DIRECTS, R_EGALITE, R_ZCULL, R_POSTES, R_TISSU_PAS, R_NOMBRE };
extern Reglage reglages[R_NOMBRE];
extern RenduConfig cfg;
extern RenduMesures mes;
extern bool emulateur;
void Dire(const char* f, ...) __attribute__((format(printf, 1, 2)));
void NonGere(const char* f, ...) __attribute__((format(printf, 1, 2)));   // compté, dit une fois
inline double Ms(u64 t) { return t * 1000.0 / 19200000.0; }

// ---- où passe le temps du fil de rendu : un seul poste court à la fois
extern u64 poste_t[P_NOMBRE], poste_h;
extern int poste_ici;
struct Poste {
    int avant;
    static void Passer(int p) { if (!reglages[R_POSTES].valeur) return; const u64 h = armGetSystemTick(); poste_t[poste_ici] += h - poste_h, poste_h = h, poste_ici = p; }
    explicit Poste(int p) : avant(poste_ici) { Passer(p); }
    ~Poste() { Passer(avant); }
};

// ---- mémoire du jeu : 8,3 Gio d'adresses réservées au GPU (la mémoire flexible du jeu finit à 0x1214000000), où chaque bloc de 2 Mio placé vient à sa place
constexpr u64 JEU = 0x1000000000ull, JEU_TAILLE = 0x214000000ull;
constexpr u32 BLOC = 21, NBLOCS = JEU_TAILLE >> BLOC;
struct Placement { u8* cpu; NvMap carte; bool gpu; u32 vers; };      // vers : rang du bloc dans les adresses du GPU, plus un (émulateur)
extern Placement placements[NBLOCS];
extern u32* pages[NBLOCS];                       // par bloc : numéro d'écriture du GPU de chaque page de 4 Kio
extern DkGpuAddr gpu_jeu;
inline u64 NumBloc(u64 a) { return ((a & 0xFFFFFFFFFFull) - JEU) >> BLOC; }   // au-delà de NBLOCS : hors du jeu
inline u8* Cpu(u64 a) { const u64 b = NumBloc(a); if (b >= NBLOCS) return nullptr; if (u8* p = placements[b].cpu) return p + (a & ((1u << BLOC) - 1)); return cfg.blocs && cfg.blocs[(a & 0xFFFFFFFFFFull) >> BLOC] ? cfg.base + (a & 0xFFFFFFFFFFull) : nullptr; }
DkGpuAddr Gpu(u64 a, u32 n, bool ecrit = false); // 0 hors du jeu ; un bloc jamais placé se lit comme des zéros
bool Contigu(u64 a, u64 n);                      // d'un seul tenant pour le processeur
bool OuvrirMemoire();
void Placer(u64 a, u64 n, u8* cpu);              // banc d'essai
void Retirer(u64 a, u64 n);
void MarquerGpu(u64 a, u64 n, u32 seq);
u32 EcritPar(u64 a, u64 n);                      // plus récente écriture du GPU dans la plage, 0 si aucune
void Propre(u64 a, u64 n);                       // le GPU va lire : les écritures du processeur sortent de son cache
// Pour les shaders qui suivent eux-mêmes un pointeur du jeu : une table donne, par page de 256 Kio, sa place dans une vue de 4 Gio au
// plus où les blocs placés se suivent. Le format est celui de gcn-recompiler-maxwell.patch.
struct VueJeu { DkGpuAddr table, vue; u32 taille, figee; };
const VueJeu& VueDuJeu();
// Le jeu en zones de 64 Kio : époque du dernier changement (écriture du GPU, sommets remis, placement), et zones où des sommets attendent
constexpr u32 NZONES = (u32)(JEU_TAILLE >> 16);
extern u32 zones[NZONES];
extern u8 zones_remises[NZONES];
void Toucher(u64 a, u64 n);
inline u32 DerniereTouche(u64 a, u64 n) {
    const u64 d = ((a & 0xFFFFFFFFFFull) - JEU) >> 16, f = ((a & 0xFFFFFFFFFFull) - JEU + n - 1) >> 16;
    if (!n || f >= NZONES || d > f) return ~0u;
    u32 m = zones[d];
    for (u64 z = d + 1; z <= f; z++) m = std::max(m, zones[z]);
    return m;
}
extern u32 epoque;                                // change dès que l'origine d'une page peut avoir changé
extern u32 tout_propre;                           // envoi du jeu pour lequel le noyau a tout vidé d'un coup
extern u32 vidage;                                // numéro de l'envoi du jeu : une page se vide une fois par envoi
extern double attente_ms;
extern u32 seq_ecriture, seq_fini;               // numéros d'écriture : le dernier donné, le dernier que le GPU a terminé

// ---- commandes
extern DkDevice dev;
extern DkQueue file_gpu;
extern DkCmdBuf cmd;                             // de l'envoi en cours
extern bool pas_a_pas;
extern std::atomic<bool> file_perdue;
extern std::string etat_lie;                     // ce que le travail en cours lie, décrit en mode travail par travail
void Decrire(const char* f, ...) __attribute__((format(printf, 1, 2)));
#define Lie(...) do { if (pas_a_pas) Decrire(__VA_ARGS__); } while (0)
bool Fautif(bool calcul, u32 a, u32 b);          // a déjà arrêté le GPU : ne se lance plus
struct Tranche { u8* cpu; DkGpuAddr gpu; u32 at; };
Tranche Prendre(u32 n, u32 align = 256);         // dans l'anneau, rendu à la fin de l'envoi
extern DkMemBlock bloc_anneau;
extern DkGpuAddr gpu_anneau;
extern u32 taille_anneau;
void Relever(std::function<void()> f);           // fait par le second fil, avant que l'image soit annoncée affichée
void Differer(std::function<void()> f);        // fait quand le GPU a fini l'envoi en cours
void Soumettre();
void AttendreFin();                              // envoie, et attend tout ce qui est parti
struct TravailVu { bool calcul; u32 numero, a, b; };
extern u32 dernier_lot, numero_envoi;
extern TravailVu travail_vu;                     // le dernier travail lancé
void NoterTravail(bool calcul, u32 numero, u32 a, u32 b); // juste avant de le lancer, pour nommer une panne
void Barriere(bool pleine = false);
extern u32 seq_barriere;                         // écritures couvertes par la dernière barrière
// Un trou est un emplacement laissé plus tôt dans l'envoi : on y met après coup les sommets et les copies dont un dessin a besoin
void CopierDansTrou(DkGpuAddr de, DkGpuAddr vers, u32 n, u32 seq);
struct Travail_;                                 // calcul regroupé remis à plus tard
u32 LancerDansTrou(Travail_* t);                 // numéro d'écriture sous lequel son résultat sera là
void Respirer();                                 // point sûr : envoie si l'anneau se remplit
DkMemBlock Allouer(int usage, u64 n, u32 drapeaux, u8** c, DkGpuAddr* g);
void Rendre(int usage, DkMemBlock b);
enum { U_ANNEAU, U_TEXTURES, U_SURFACES, U_CODE, U_DIVERS, U_ECRAN };

// ---- images
inline u64 AdresseImage(const u32* t) { return (u64)(t[1] & 0x3F) << 40 | (u64)t[0] << 8; }   // les deux bits suivants sont le type de mémoire
struct Zone { int tas = -1; u32 bloc = 0, at = 0, n = 0; };
struct Surface {
    u64 adresse, stencil;
    u32 l, h, couches, format, rl, rh;           // taille du jeu, puis taille réelle
    float ech;
    bool profondeur, stockage;
    DkImage image;
    Zone zone;
    u32 generation, seq = 0, meta[8] = {};       // meta : dernier effacement rapide pris, par couche
};
struct Texture { DkImage image; Zone zone; u64 adresse; u32 octets, derniere, empreinte, verifie, generation, niveaux, saut; };   // saut : niveaux les plus fins laissés de côté
void OuvrirImages();
DkResHandle VueLue(const u32 t[8], const Unite& u, float* echelle, bool* attendre);
DkResHandle VueEcrite(const u32 t[8], Surface** s);
u32 SamplerDe(const u32 s[4], bool compare);
Surface* SurfaceA(u64 a);
Surface* SurfacePour(u64 a, u32 l, u32 h, u32 couches, u32 format, bool profondeur, bool stockage);
DkImageView VueCible(Surface* s, u32 couche);
u32 VueSurface(Surface* s);                      // descripteur de lecture
void ImagesEcrites(u64 a, u64 n);                // le processeur a écrit là
void ImageSuivante();
void CopieDeSurface(Surface* de, Surface* vers);
extern DkGpuAddr gpu_images, gpu_samplers;

// ---- étages
struct Prog;                                     // toutes les permutations d'un programme
struct Compile {
    EtageRendu r;
    const u32* prog; const Tampon* tampons; const Image_* images; const Sampler_* samplers; const Attribut* attributs;
    const Emplacement* places; const ChampInfo* champs; const Unite* unites; const int16_t* stockage;
    DkShader shader, tot;                        // tot : tests de profondeur avant le shader
    bool a_tot;
    std::unique_ptr<Compile> lot;                // même programme, calculs regroupés
    void* objet;                                 // gcn_shader
    u32 role;
    u64 tables;                                  // empreinte du programme de lecture des tables
};
enum { ROLE_AUCUN, ROLE_TISSU, ROLE_AO, ROLE_AO_FLOU, ROLE_CAPSULES, ROLE_CAPSULES_DESSIN, ROLE_CAPSULES_FLOU, ROLE_PREPARE, ROLE_VITESSE, ROLE_BLOOM, ROLE_TON, ROLE_FLOU, ROLE_MOUVEMENT, ROLE_COMPOSITION, ROLE_ECRAN, ROLE_COPIE };
bool OuvrirPack(const char* chemin);
bool TablesDe(const Compile& e, const u32* ud, bool (*lire)(void*, u64, void*, u64), u32* plat); // lecture des tables par gcn-recompiler, toutes opérations comprises
Compile* EtagePour(const u32* regs, int stade);  // nul : pas encore prêt
bool ChargerCode(DkShader* s, const void* dksh, u32 n, bool tot);
const u32* Aplatir(const Compile& e, const u32* ud, int stade); // tables du jeu mises à plat ; garde le dernier résultat de chaque stade
void FermerShaders();

// ---- dessins
void OuvrirDessins();
void Dessiner(const u32* regs, u32 op, const u32* p, u64 base_index, u32 type_index, u32 instances, u32 cb_l_h[8], u32 db_l_h);
extern u32 calculs_envoi;                        // calculs lancés dans l'envoi en cours
void Calculer(const u32* regs, const u32* sh, u32 x, u32 y, u32 z);
void EcritureMeta(u64 a, u64 n);
void Presenter(u64 adresse);
extern u32 contexte;                             // change à chaque écriture des registres de contexte
void Oublier();                                  // rien n'est lié
void ExecuterLot(const std::vector<Travail_*>& l);
extern DkGpuAddr gpu_gds;
extern u32 taches;                               // travaux de l'envoi en cours
void ImageDeDessinsSuivante();

#ifdef TRACE
extern FILE* trace_fichier;
extern int muet, borne_a, borne_b;              // travaux tus pour chercher un coupable : 1 tout, 2 calculs, 4 lots, 8 dessins, hors de [a, b[
#define Muet(n, k) (muet & (n) && ((int)(k) < borne_a || (int)(k) >= borne_b))
inline void Trace(const char* f, ...) { if (!trace_fichier) return; va_list a; va_start(a, f); vfprintf(trace_fichier, f, a); va_end(a); fputc('\n', trace_fichier); fflush(trace_fichier); }
#else
#define Trace(...) ((void)0)
#define Muet(n, k) false
#endif
