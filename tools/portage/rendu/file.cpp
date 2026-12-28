// Files du jeu, paquets PM4, envois au GPU et leur fin. Un fil de rendu exécute tout ; un second attend le GPU et prévient le jeu.
#include <atomic>
#include <condition_variable>
#include <deque>
#include <malloc.h>
#include <mutex>
#include <stdarg.h>
#include <utility>
#include <unistd.h>
#include "interne.h"
namespace ps4gnm { void SetRegDefaults(uint32_t* regs); }

#ifdef TRACE
int muet, borne_a, borne_b = 1 << 30;
FILE* trace_fichier;                           // construction de mise au point, dans l'émulateur seulement
#endif
bool pas_a_pas;                                  // un envoi attendu par travail : une panne désigne le sien
RenduConfig cfg;
RenduMesures mes;
static RenduMesures vues_mes;                    // copie rendue à rendu_mesures, une image finie
bool emulateur;
std::atomic<bool> file_perdue;                      // posé par le fil de fin, levé par le fil de rendu
void CausePanne(DkQueue q, char* o, size_t n);
void Condamner(DkQueue q);
extern "C" bool AttendreFence(DkFence* f, s32 us);
bool FileEnErreur(DkQueue q);
std::mutex m_queue;                                // la file de deko3d : le fil de rendu s'en sert, le fil de fin la vérifie
TravailVu travail_vu;
static TravailVu travaux[16384];                 // les derniers lancés
static u32 ntravaux;
void NoterTravail(bool calcul, u32 numero, u32 a, u32 b) { travaux[ntravaux++ % std::size(travaux)] = travail_vu = {calcul, numero, a, b}; }
u32 dernier_lot;
const char *rendu_pack, *rendu_repli;
Reglage reglages[R_NOMBRE] = {{"echelle", 750}, {"tissu", 0}, {"ombres", 0}, {"ao", 0}, {"effets", 0}, {"lisser", 1}, {"agrandir", 2}, {"compression", 1}, {"textures_mio", 220}, {"cache_cpu", 1}, {"barrieres", 0}, {"directs", 0}, {"egalite", 0}, {"zcull", 1}, {"postes", 0}, {"tissu_pas", 0}};
u32 calculs_envoi;
u64 poste_t[P_NOMBRE], poste_h;
int poste_ici = P_ATTENTE;
u32 contexte = 1;
static Reglage demandes[R_NOMBRE];
static std::mutex m_journal;
void Dire(const char* f, ...) {
    char b[400];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    std::lock_guard l(m_journal);
    if (cfg.journal) cfg.journal(b);
}
static std::unordered_map<std::string, u32> comptes;
void NonGere(const char* f, ...) {
    char b[200];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    if (!comptes[b]++) Dire("[rendu] image %lu : %s", mes.images, b);
}

// ---------------------------------------------------------------- pannes du GPU
std::string etat_lie;
void Decrire(const char* f, ...) {
    char b[300];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    if (etat_lie.size() < 12000) (etat_lie += b) += '\n';
}
struct Faute { bool calcul; u32 a, b; };
static std::vector<Faute> fautes;                  // sous m_journal
static u32 pannes;
bool Fautif(bool calcul, u32 a, u32 b) { if (fautes.empty()) return false; std::lock_guard l(m_journal); for (auto& f : fautes) if (f.calcul == calcul && f.a == a && f.b == b) return true; return false; }

// ---------------------------------------------------------------- deko3d
DkDevice dev;
DkQueue file_gpu;
DkCmdBuf cmd;
DkMemBlock bloc_anneau;
DkGpuAddr gpu_anneau;
u32 taille_anneau = 48 << 20, taches;
DkSwapchain chaine;
DkImage ecrans[3];
static u8* cpu_anneau;
static void Deboguer(void*, const char* c, DkResult r, const char* m) {
    Trace("deko3d %s %d %s", c, (int)r, m ? m : "");
    static int n;
    if (n++ < 60) Dire("[rendu] deko3d : %s, résultat %d, %s", c, (int)r, m ? m : "");
}
#ifdef TRACE
extern "C" Result __real_errorApplicationCreate(ErrorApplicationConfig* c, const char* a, const char* b);
extern "C" Result __wrap_errorApplicationCreate(ErrorApplicationConfig* c, const char* a, const char* b) { Trace("FENÊTRE %s | %s", a, b); return __real_errorApplicationCreate(c, a, b); }
#endif
static u64 octets[6];
static u8* reserve[2];                           // émulateur seulement
static u64 pris[2];
static std::vector<std::pair<u8*, u64>> rendus[2];
static std::unordered_map<DkMemBlock, u8*> porteurs;
DkMemBlock Allouer(int usage, u64 n, u32 drapeaux, u8** c, DkGpuAddr* g) {
    n = (n + 0xFFF) & ~0xFFFull;
    DkMemBlockMaker m;
    dkMemBlockMakerDefaults(&m, dev, (u32)n);
    m.flags = drapeaux;
    // deko3d s'arrête quand il ne trouve pas de mémoire : on la prend avant lui, et l'appelant se passe d'image
    u8* m0 = nullptr;
    if (emulateur) { // Ryujinx recopie des images vers la mémoire en débordant : loin du tas, et les images loin du reste
        const int i = drapeaux & DkMemBlockFlags_Image ? 1 : 0;
        const u64 t = i ? 640ull << 20 : 128ull << 20, k = (n + 0x1FFFF) & ~0x1FFFFull;
        if (!reserve[i]) reserve[i] = (u8*)memalign(2 << 20, t);
        for (auto it = rendus[i].begin(); it != rendus[i].end() && !m0; ++it) if (it->second == k) { m0 = it->first, rendus[i].erase(it); break; }
        if (!m0 && reserve[i] && pris[i] + k <= t) m0 = reserve[i] + pris[i], pris[i] += k;
    }
    if (!m0) m0 = (u8*)memalign(0x1000, n);
    if (!m0) {
        static u32 dits;
        if (dits++ < 8) { const struct mallinfo q = mallinfo(); Dire("[rendu] plus de mémoire pour %lu Kio, usage %d ; tas %zu Kio pris, %zu Kio rendus", n >> 10, usage, (size_t)q.uordblks >> 10, (size_t)q.fordblks >> 10); }
        return nullptr;
    }
    m.storage = m0;
    DkMemBlock b = dkMemBlockCreate(&m);
    if (!b) { NonGere("bloc de %lu Kio refusé", n >> 10); return nullptr; }
    porteurs[b] = m0;
    if (c) *c = drapeaux & DkMemBlockFlags_CpuAccessMask ? (u8*)dkMemBlockGetCpuAddr(b) : nullptr;
    if (g) *g = dkMemBlockGetGpuAddr(b);
    octets[usage] += n;
    Trace("bloc %d %lu Kio cpu %p gpu %lx", usage, n >> 10, dkMemBlockGetCpuAddr(b), dkMemBlockGetGpuAddr(b));
    return b;
}
void Rendre(int usage, DkMemBlock b) {
    const u64 n = dkMemBlockGetSize(b);
    u8* m = porteurs[b];
    porteurs.erase(b);
    octets[usage] -= n;
    dkMemBlockDestroy(b);
    for (int i = 0; i < 2; i++) if (reserve[i] && m >= reserve[i] && m < reserve[i] + pris[i]) { rendus[i].push_back({m, (n + 0x1FFFF) & ~0x1FFFFull}); return; }
    free(m);
}

// ---------------------------------------------------------------- envois
struct Etiquette { u64 a; u32 type, bas, haut, irq; bool interruption; };
struct Envoi {
    u32 numero, seq, calculs = 0, no_image = 0;
    bool parti = false;                            // faux : la file était déjà en panne
    u64 anneau;
    std::string etat;                              // ce qu'il lie, en mode travail par travail
    TravailVu vu;                                  // le dernier dessin ou calcul
    u32 premier = 0, dernier = 0;                  // ses travaux
    DkCmdBuf c, trous;
    DkFence fin;
    std::vector<Etiquette> etiquettes;
    std::vector<std::function<void()>> differes;  // sur le fil de rendu
    std::function<void()> releve;                 // copie de l'écran à rapatrier, avant d'annoncer l'image affichée
    void (*atteint)(void*) = nullptr, (*affiche)(void*) = nullptr;
    void* donnee = nullptr;
    bool image = false, fini = false;
    double cpu = 0;
};
static std::unique_ptr<Envoi> ici;                // en cours d'écriture
static std::deque<std::unique_ptr<Envoi>> partis; // sous m_fin
static std::mutex m_fin;
static std::condition_variable c_fin, c_parti;
static std::vector<DkCmdBuf> cmds_libres;
static u64 tete = 0, libre = 0, debut_envoi = 0;                    // anneau, en octets depuis toujours
static u32 presents;
u32 numero_envoi;
struct Copie { DkGpuAddr de, vers; u32 n; };
struct Trou { size_t place; u32 seq; std::vector<Travail_*> lots; std::vector<Copie> copies; };
static std::vector<Trou> trous;
static std::vector<DkCmdList> listes;
struct Virtuelle { u64 a, valeur; u32 type, envoi; };
// Le jeu remet une étiquette à zéro dès qu'il la voit écrite. Le fil de fin avance donc ce numéro AVANT de les écrire : au pire une
// attente lit l'ancienne valeur et se revérifie, jamais elle ne croit encore vraie une étiquette que le jeu a déjà reprise.
static std::atomic<u32> envoi_fini;
static struct Etiquettes_ {
    static constexpr u32 N = 16384;
    Virtuelle t[N];
    static u32 Rang(u64 a) { return (u32)(a >> 2 ^ a >> 13) & (N - 1); }
    Virtuelle* Trouver(u64 a) {
        for (u32 i = Rang(a), k = 0; k < 256 && t[i].a; k++, i = (i + 1) & (N - 1)) if (t[i].a == a) return t[i].envoi > envoi_fini ? &t[i] : nullptr;
        return nullptr;
    }
    void Poser(u64 a, u64 valeur, u32 type, u32 envoi) {
        Virtuelle* v = nullptr;
        for (u32 i = Rang(a), k = 0; k < 256; k++, i = (i + 1) & (N - 1)) {
            if (t[i].a == a || !t[i].a) { if (!v || t[i].a == a) v = &t[i]; break; }
            if (!v && t[i].envoi <= envoi_fini) v = &t[i]; // place périmée ; on cherche encore l'adresse plus loin
        }
        if (!v) { NonGere("trop d'étiquettes en attente"); return; }
        *v = {a, valeur, type, envoi};
    }
} virtuelles; // étiquettes écrites par le GPU plus tard, déjà vraies pour nos files
struct Repere { u64 compteur, temps; };
static Repere* reperes;
static DkGpuAddr gpu_reperes;
double attente_ms;                          // du fil de rendu, hors de son temps de travail

static std::mutex m_ecrites, m_places;
static std::vector<std::pair<u64, u64>> ecrites;    // annoncé par les fils du jeu, pris en compte par le fil de rendu
static void PrendreEcrites() {
    static std::vector<std::pair<u64, u64>> l;
    { std::lock_guard v(m_ecrites); l.swap(ecrites); }
    if (l.empty()) return;
    std::sort(l.begin(), l.end());                                 // les plages voisines se rejoignent : chacune parcourt toutes les textures
    size_t k = 0;
    for (size_t i = 1; i < l.size(); i++) if (l[i].first <= l[k].first + l[k].second) l[k].second = std::max(l[k].second, l[i].first + l[i].second - l[k].first); else l[++k] = l[i];
    l.resize(k + 1);
    for (auto& [a, n] : l) {
        const u64 d = (a + 0xFFF) & ~0xFFFull, f = (a + n) & ~0xFFFull; // une page partagée avec un calcul garde sa marque
        if (f > d) MarquerGpu(d, f - d, 0);
        ImagesEcrites(a, n);
    }
    l.clear();
}
static void AjouterMemoire(void*, DkCmdBuf c, size_t n) {
    const Tranche t = Prendre(std::max<u32>((u32)n, 96 << 10), DK_CMDMEM_ALIGNMENT);
    dkCmdBufAddMemory(c, bloc_anneau, t.at, std::max<u32>((u32)n, 96 << 10));
}
static DkCmdBuf NouveauCmd() {
    if (!cmds_libres.empty()) {                     // dkCmdBufClear revient au début du dernier morceau reçu, que l'anneau a déjà donné à d'autres
        DkCmdBuf c = cmds_libres.back();
        cmds_libres.pop_back();
        AjouterMemoire(nullptr, c, 0);
        return c;
    }
    DkCmdBufMaker m;
    dkCmdBufMakerDefaults(&m, dev);
    m.cbAddMem = AjouterMemoire;
    return dkCmdBufCreate(&m);
}
static void Recolter(bool attendre) {               // m_fin libre
    std::unique_lock l(m_fin);
    if (attendre && !partis.empty()) { const u64 t = armGetSystemTick(); Poste poste(P_ATTENTE); c_fin.wait(l, [] { return partis.front()->fini; }); attente_ms += Ms(armGetSystemTick() - t); }
    while (!partis.empty() && partis.front()->fini) {
        auto e = std::move(partis.front());
        partis.pop_front();
        l.unlock();
        seq_fini = e->seq, libre = e->anneau, epoque++;
        if (e->image) presents--;
        for (auto& f : e->differes) f();
        for (DkCmdBuf c : {e->c, e->trous}) dkCmdBufClear(c), cmds_libres.push_back(c);
        l.lock();
    }
}
Tranche Prendre(u32 n, u32 align) {
    u64 at = (tete + align - 1) / align * align;
    if (at % taille_anneau + n > taille_anneau) at = (at / taille_anneau + 1) * taille_anneau;
    while (at + n - libre > taille_anneau) {
        bool vide;
        { std::lock_guard l(m_fin); vide = partis.empty(); }
        if (vide) { NonGere("anneau trop petit pour un seul envoi"); libre = at + n - taille_anneau; break; }
        Recolter(true);
    }
    tete = at + n;
    const u32 o = (u32)(at % taille_anneau);
    return {cpu_anneau + o, gpu_anneau + o, o};
}
static bool morte;                                 // plus aucune file : le jeu continue sans image
static void DebutEnvoi() {
    dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_L2Cache);
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, gpu_reperes + ici->numero % 64 * 2 * sizeof(Repere));
    dkCmdBufBindImageDescriptorSet(cmd, gpu_images, 8192);
    dkCmdBufBindSamplerDescriptorSet(cmd, gpu_samplers, 1024);
    DkMultisampleState ms;
    dkMultisampleStateDefaults(&ms);
    dkCmdBufBindMultisampleState(cmd, &ms);
}
static void Commencer() {
    ici = std::make_unique<Envoi>();
    ici->numero = ++numero_envoi, ici->c = NouveauCmd(), ici->trous = NouveauCmd();
    cmd = ici->c;
    DebutEnvoi();
    taches = 0, calculs_envoi = 0, debut_envoi = tete;
}
static void Panne(Envoi* e);
static DkQueueMaker modele_file;
static void Reparer() {                             // la file est morte : une neuve, et ce qui était enregistré pour l'ancienne est perdu
    { std::unique_lock l(m_fin); c_fin.wait(l, [] { for (auto& p : partis) if (!p->fini) return false; return true; }); }
    Condamner(file_gpu);
    dkQueueDestroy(file_gpu);
    file_gpu = dkQueueCreate(&modele_file);
    if (!file_gpu || pannes > 40) { Dire("[rendu] %s", file_gpu ? "trop de pannes, le rendu s'arrête" : "la file du GPU ne se rouvre pas"); morte = true; return; }
    for (DkCmdBuf* c : {&ici->c, &ici->trous}) dkCmdBufClear(*c), AjouterMemoire(nullptr, *c, 0);
    listes.clear(), trous.clear();
    cmd = ici->c;
    DebutEnvoi();
    seq_barriere = seq_ecriture;
    Oublier();
    file_perdue = false;
}
void Relever(std::function<void()> f) { ici->releve = std::move(f); }
void Differer(std::function<void()> f) { ici->differes.push_back(std::move(f)); }
void Soumettre() {
    Trace("envoi %u", ici->numero);
    Poste poste(P_ENVOIS);
    if (file_perdue && !morte) Reparer();
    dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_L2Cache);
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, gpu_reperes + (ici->numero % 64 * 2 + 1) * sizeof(Repere));
    listes.push_back(dkCmdBufFinishList(cmd));
    cmd = ici->trous;
    const size_t avant_lots = etat_lie.size();
    size_t place = 0;                               // dernier trou rempli
    for (auto& t : trous) {
        if (t.lots.empty() && t.copies.empty()) continue;
        const u32 b = seq_barriere;
        dkCmdBufBarrier(cmd, DkBarrier_Primitives, DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
        if (!t.lots.empty()) ExecuterLot(t.lots);
        dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
        for (auto& c : t.copies) if (!Muet(32, 0)) dkCmdBufCopyBuffer(cmd, c.de, c.vers, c.n);
        if (!t.copies.empty()) dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
        seq_barriere = b;
        listes[t.place] = dkCmdBufFinishList(cmd);
        for (auto& c : t.copies) Lie("copie vers les constantes : 0x%lx, %u octets", c.de - gpu_jeu + JEU, c.n);
        place = t.place + 1;
        mes.trous++;
    }
    trous.clear();
#ifdef TRACE
    if (muet & 1) listes.clear();
#endif
    ici->calculs = calculs_envoi, ici->no_image = (u32)mes.images;
    for (;;) { // et tout ce qui est parti compte
        u32 k = calculs_envoi;
        { std::lock_guard l(m_fin); for (auto& p : partis) k += p->calculs; if (partis.empty()) k = 0; }
        if (k <= 450) break;
        Recolter(true);
    }
    if (pas_a_pas && place && !file_perdue) {       // les sommets à la demande partent d'abord, seuls : une panne dit si c'est eux
        for (size_t i = 0; i < place; i++) if (listes[i]) dkQueueSubmitCommands(file_gpu, std::exchange(listes[i], 0));
        DkFence f;
        dkQueueSignalFence(file_gpu, &f, true);
        dkQueueFlush(file_gpu);
        const bool passe = dkFenceWait(&f, emulateur ? 600000000000 : 4000000000) == DkResult_Success;
        if (!passe || dkQueueIsInErrorState(file_gpu)) {
            Envoi e;
            e.numero = ici->numero, e.vu = {true, 0, dernier_lot, 0}, e.etat = "sommets à la demande, avant ce travail\n" + etat_lie.substr(std::min(avant_lots, etat_lie.size()));
            Panne(&e);
        }
    }
    m_queue.lock();
    if (!file_perdue && !FileEnErreur(file_gpu)) {  // après une panne, le jeu continue sans image plutôt que d'attendre
        for (DkCmdList l : listes) if (l) dkQueueSubmitCommands(file_gpu, l);
        dkQueueSignalFence(file_gpu, &ici->fin, true);
        dkQueueFlush(file_gpu);
        ici->parti = true;
    }
    m_queue.unlock();
    listes.clear();
    if (pas_a_pas) ici->etat = std::move(etat_lie), etat_lie.clear();
    static u32 deja;
    ici->premier = deja, ici->dernier = deja = ntravaux;
    ici->vu = travail_vu, ici->seq = seq_ecriture, ici->anneau = tete, seq_barriere = seq_ecriture;
    if (ici->image) presents++;
    mes.envois++;
    { std::lock_guard l(m_fin); partis.push_back(std::move(ici)); }
    c_parti.notify_one();
    Recolter(false);
    Commencer();
}
void AttendreFin() {
    Soumettre();
    Poste poste(P_ATTENTE);
    { std::unique_lock l(m_fin); c_fin.wait(l, [] { for (auto& p : partis) if (!p->fini) return false; return true; }); }
    Recolter(false);
}
void Respirer() {
    if (pas_a_pas && taches) AttendreFin();
    if (emulateur && taches >= 60 && !Muet(1, 0)) Soumettre();       // sans lots, Ryujinx refuse un envoi de plusieurs centaines de calculs
    // La file du noyau tient 2048 entrées, un calcul en prend deux ou trois : au-delà, deko3d s'arrête net
    if (tete - debut_envoi > taille_anneau / 2 || calculs_envoi >= 200) Soumettre();
}
void Barriere(bool pleine) {
    pleine |= reglages[R_BARRIERES].valeur;
    dkCmdBufBarrier(cmd, pleine ? DkBarrier_Full : DkBarrier_Primitives, DkInvalidateFlags_Image | DkInvalidateFlags_Shader | (pleine ? DkInvalidateFlags_L2Cache : 0)); // une copie passe par un autre moteur
    seq_barriere = seq_ecriture;
    mes.barrieres++;
}
static Trou& TrouPour(u32 seq) {
    if (!trous.empty() && trous.back().seq >= seq) return trous.back();
    listes.push_back(dkCmdBufFinishList(cmd));
    trous.push_back({listes.size(), seq_ecriture, {}, {}});
    listes.push_back(0);
    seq_barriere = seq_ecriture;                    // un trou rempli finit par une barrière ; vide, rien n'était à attendre
    Barriere();
    return trous.back();
}
void CopierDansTrou(DkGpuAddr de, DkGpuAddr vers, u32 n, u32 seq) { TrouPour(seq).copies.push_back({de, vers, n}); }
u32 LancerDansTrou(Travail_* t) { Trou& o = TrouPour(0); o.lots.push_back(t); return o.seq; }

static struct { u32 image; double ms; } gpu_images_ms[8]; // sous m_fin
static void Etiqueter(const Etiquette& t) {         // le GPU est passé
    u32* p = (u32*)Cpu(t.a);
    if (p) {
        if (t.type == 1) __atomic_store_n(p, t.bas, __ATOMIC_RELEASE);
        else if (t.type >= 2 && t.type <= 4) __atomic_store_n((u64*)Cpu(t.a & ~7ull), t.type == 2 ? (u64)t.bas | (u64)t.haut << 32 : armTicksToNs(armGetSystemTick()), __ATOMIC_RELEASE);
    }
    if (t.interruption && cfg.interruption) cfg.interruption(t.irq);
}
static bool arret;
static void Panne(Envoi* e) {                       // sur le second fil
    char cause[120];
    CausePanne(file_gpu, cause, sizeof cause);
    pannes++;
    Dire("[rendu] PANNE DU GPU %u : image %lu, envoi %u, %s%s %u, shaders %08x %08x ; %s", pannes, mes.images, e->numero, pas_a_pas ? "" : "au plus tard ", e->vu.calcul ? "calcul" : "dessin", e->vu.numero, e->vu.a, e->vu.b, cause);
    std::string l;                                 // tout ce que cet envoi a lancé, dans l'ordre : le fautif en est
    for (u32 i = e->dernier - e->premier > 2048 ? e->dernier - 2048 : e->premier; i != e->dernier;) {
        const TravailVu& t = travaux[i % std::size(travaux)];
        u32 n = 1;
        for (; i + n != e->dernier; n++) if (const TravailVu& u = travaux[(i + n) % std::size(travaux)]; u.calcul != t.calcul || u.a != t.a || u.b != t.b) break;
        char b[64];
        snprintf(b, sizeof b, t.calcul ? t.b ? " lot%u %08x" : " c%u %08x" : " d%u %08x+%08x", t.numero, t.a, t.b);
        l += b;
        if (n > 1) l += " x" + std::to_string(n);
        i += n;
        if (l.size() > 300 || i == e->dernier) Dire("[rendu]   lancés :%s", l.c_str()), l.clear();
    }
    for (size_t i = 0; i < e->etat.size();) { const size_t f = e->etat.find('\n', i); Dire("    %s", e->etat.substr(i, f - i).c_str()); i = f == std::string::npos ? f : f + 1; }
    if (pas_a_pas) { std::lock_guard l(m_journal); fautes.push_back({e->vu.calcul, e->vu.a, e->vu.b}); }
    file_perdue = true;
}
static void Fin(void*) {                            // second fil
    for (;;) {
        Envoi* e = nullptr;
        {
            std::unique_lock l(m_fin);
            c_parti.wait(l, [&] { for (auto& p : partis) if (!p->fini) { e = p.get(); return true; } return arret; });
            if (!e) return;
        }
        for (u32 essai = 0; !file_perdue; essai++) {
            const bool passe = e->parti && AttendreFence(&e->fin, 500000);
            bool erreur = false;
            if (!passe) { std::lock_guard l(m_queue); erreur = FileEnErreur(file_gpu); }
#ifdef TRACE
            if (muet & 64 && (pas_a_pas ? !e->vu.calcul && e->vu.a && mes.images == 10 && e->vu.numero == 610 : e->numero == 60)) { Panne(e); break; } // panne simulée
#endif
            if (passe && !erreur) break;
            if (erreur || essai >= (emulateur ? 90u : 8u)) Panne(e);
        }
        Trace("fini %u", e->numero);
        {
            const u32 k = e->numero % 64 * 2;
            const double d = (double)(reperes[k + 1].temps - reperes[k].temps) * 625 / 384 / 1e6;
            std::lock_guard l(m_fin);
            auto& g = gpu_images_ms[e->no_image % 8];
            if (g.image != e->no_image) g = {e->no_image, 0};
            if (d >= 0 && d < 1e6) g.ms += d;      // rien d'écrit si l'envoi s'est perdu
        }
        envoi_fini = e->numero;
        for (auto& t : e->etiquettes) Etiqueter(t);
        if (e->releve) e->releve();
        if (e->atteint) e->atteint(e->donnee);
        if (e->affiche) e->affiche(e->donnee);
        { std::lock_guard l(m_fin); e->fini = true; }
        c_fin.notify_all();
    }
}

// ---------------------------------------------------------------- paquets
enum { PROFONDEUR = 5, NFILES = 57, GRAPHIQUE = 56 };
struct Cadre { const u32* mots; u32 n, pc; };
struct Suite { Cadre c[PROFONDEUR]; int p = -1; };
struct Tache {
    Suite de, ce;
    u64 lecture = 0; u32 position = 0;
    bool presente = false, vu = false, suite = false; u64 ecran = 0; // suite : même appel du jeu que la tâche d'avant
    void (*atteint)(void*) = nullptr, (*affiche)(void*) = nullptr; void* donnee = nullptr;
};
struct FileJeu { std::deque<Tache> t; u32 ce = 0, dc = 0, irq = 0; u64 attente = 0; u32 cs[0x100] = {}; u64 indirect = 0; };
static FileJeu files[NFILES];
static std::mutex m_files;
static std::condition_variable c_reveil, c_vide;
static int attendu;                                // appels à rendu_attendre en cours
static bool vide = true;                           // sous m_files : aucune tâche, et tout ce qu'elles ont écrit est parti au GPU. Sans tâche mais pas encore envoyé, la mémoire du jeu sert toujours
static u32 en_cours;
static u32 R[0x10000];
static u8 constantes[0x10000];
static u64 base_index;
static u32 type_index, taille_index, instances = 1, cbd[8], dbd;
static u64 base_indirecte;
static u64 A(u32 b, u32 h) { return (u64)b | (u64)(h & 0xFFFF) << 32; }

static void PoserEtiquette(u64 a, u32 type, u32 bas, u32 haut, bool irq, u32 num) {
    if (type) virtuelles.Poser(a, type == 1 ? bas : (u64)bas | (u64)haut << 32, type, ici->numero);
    ici->etiquettes.push_back({a, type, bas, haut, num, irq});
    taches++;
}
static bool Satisfait(const u32* p) {
    if (!(p[0] >> 4 & 1)) return true;
    const u64 a = A(p[1] & ~3u, p[2]);
    u32 v;
    if (const Virtuelle* w = virtuelles.Trouver(a)) { if (w->type >= 3) return true; v = (u32)w->valeur; }
    else if (w = virtuelles.Trouver(a - 4); w && w->type == 2) v = (u32)(w->valeur >> 32);
    else { const u32* m = (const u32*)Cpu(a); if (!m) return true; v = __atomic_load_n(m, __ATOMIC_ACQUIRE); }
    v &= p[4];
    switch (p[0] & 7) { case 1: return v < p[3]; case 2: return v <= p[3]; case 3: return v == p[3]; case 4: return v != p[3]; case 5: return v >= p[3]; case 6: return v > p[3]; default: return true; }
}
static void EcrireMemoire(u64 a, const void* d, u32 n) {       // dans l'ordre des commandes du GPU
    if (!n) return;
    const DkGpuAddr g = Gpu(a, n, true);
    if (!g) return;
    if (n == 4 || n == 8) { u64 v = 0; memcpy(&v, d, n); virtuelles.Poser(a, v, n == 4 ? 1u : 2u, ici->numero); ici->etiquettes.push_back({a, n == 4 ? 1u : 2u, (u32)v, (u32)(v >> 32), 0, false}); }
    const Tranche t = Prendre(n);
    memcpy(t.cpu, d, n);
    Barriere(true);
    if (!Muet(32, 0)) dkCmdBufCopyBuffer(cmd, t.gpu, g, n);
    MarquerGpu(a, n, ++seq_ecriture);
    EcritureMeta(a, n);
    Barriere(true);
    taches++;
}
static void Copier(const u32* p) {
    const u32 vers = p[0] >> 20 & 3, de = p[0] >> 29 & 3, n = p[5] & 0x1FFFFF;
    if (!n || p[3] == 0x3022C || (p[5] >> 26 & 3)) return;
    const u64 ad = A(p[3], p[4]), as = A(p[1], p[2]);
    if (de == 2) {
        if (n > 4 << 20) { NonGere("remplissage de %u Kio", n >> 10); return; }
        std::vector<u32> v((n + 3) / 4, p[1]);
        if (vers == 1) { const Tranche t = Prendre(n); memcpy(t.cpu, v.data(), n); Barriere(true); dkCmdBufCopyBuffer(cmd, t.gpu, gpu_gds + (p[3] & 0xFFFF), n); Barriere(true); }
        else EcrireMemoire(ad, v.data(), n);
        return;
    }
    const DkGpuAddr gd = vers == 1 ? gpu_gds + (p[3] & 0xFFFF) : Gpu(ad, n, true), gs = de == 1 ? gpu_gds + (p[1] & 0xFFFF) : Gpu(as, n);
    if (!gd || !gs) return;
    if (de != 1) Propre(as, n);
    Barriere(true);
    if (!Muet(32, 0)) dkCmdBufCopyBuffer(cmd, gs, gd, n);
    if (vers != 1) MarquerGpu(ad, n, ++seq_ecriture), EcritureMeta(ad, n);
    Barriere(true);
    taches++;
}
static void Entrer(Suite* f, const u32* p, bool anneau) {
    const u64 a = A(p[0] & ~3u, p[1]);
    const u32 n = p[2] & 0xFFFFF;
    if (!n || !Contigu(a, n * 4)) return;
    if ((p[2] >> 20 & 1) && !(anneau && f->p == 0)) f->p--;
    if (f->p + 1 < PROFONDEUR) f->c[++f->p] = {(const u32*)Cpu(a), n, 0};
}
static void Calcul(FileJeu* q, bool graphique, u32 x, u32 y, u32 z) {
    if (!x || !y || !z) return;
    Respirer();
    Calculer(R, graphique ? &R[0x2E00] : q->cs, x, y, z);
    taches++;
}
static void Dessin(u32 op, const u32* p) { Respirer(); Dessiner(R, op, p, base_index, type_index, instances, cbd, dbd); taches++; }

// Arguments en mémoire : {nombre, instances, premier indice, sommet de base, première instance}, sans le sommet de base s'il n'y a pas d'indices.
static void Indirect(bool indices, u64 args, u32 reg_sommet, u32 reg_instance) {
    if (!reg_sommet && !reg_instance) {
        const u32 w[3] = {(u32)args, (u32)(args >> 32), taille_index};
        return Dessin(indices ? 0x25 : 0x24, w);
    }
    // le jeu veut deux des arguments dans des registres du shader : le processeur doit les lire
    if (EcritPar(args, 20) > seq_fini) NonGere("dessin indirect : arguments attendus du GPU"), AttendreFin();
    const u32* m = Contigu(args, 20) ? (const u32*)Cpu(args) : nullptr;
    if (!m) return;
    armDCacheFlush((void*)m, 20);
    u32 a[5];
    memcpy(a, m, 20);
    if (!a[0] || !a[1]) return;
    if (reg_sommet && reg_sommet < 0x400) R[0x2C00 + reg_sommet] = indices ? a[3] : a[2];
    if (reg_instance && reg_instance < 0x400) R[0x2C00 + reg_instance] = indices ? a[4] : a[3];
    const u32 avant = instances, w[3] = {indices ? taille_index : a[0], a[2], a[0]};
    instances = a[1];
    Dessin(indices ? 0x35 : 0x2D, w);
    instances = avant;
}

// Vrai : suite finie. Faux : arrêtée sur une attente. `ce` : moteur des constantes.
static bool Avancer(FileJeu* q, Suite* f, bool graphique, bool ce, bool force) {
    while (f->p >= 0) {
        Cadre* c = &f->c[f->p];
        if (c->pc >= c->n) { f->p--; continue; }
        const u32 t = c->mots[c->pc], op = t >> 8 & 0xFF, n = (t >> 16 & 0x3FFF) + 1;
        if (t >> 30 != 3 || t == 0xFFFF1000u) { c->pc += t >> 30 == 0 && t ? 2 + (t >> 16 & 0x3FFF) : 1; continue; }
        if (c->pc + 1 + n > c->n) { f->p--; continue; }
        const u32* p = &c->mots[c->pc + 1];
        u32 saut = 0;
        const auto registres = [&](u32 base) {
            const u32 r = base + (p[0] & 0xFFFF);
            if (!graphique && r >= 0x2E00 && r + n - 1 <= 0x2F00) memcpy(&q->cs[r - 0x2E00], p + 1, (n - 1) * 4);
            else if (r + n - 1 <= 0x10000) memcpy(&R[r], p + 1, (n - 1) * 4);
        };
        if (!ce) switch (op) {
        case 0x68: registres(0x2000); break;
        case 0x76: registres(0x2C00); break;
        case 0x79: registres(0xC000); break;
        case 0x69: { // le jeu met la taille utile des cibles dans un NOP derrière leurs registres
            const u32 q0 = 0xA000 + (p[0] & 0xFFFF);
            if (q0 + n - 1 <= 0x10000 && memcmp(&R[q0], p + 1, (n - 1) * 4)) registres(0xA000), contexte++; // le jeu réécrit surtout les mêmes valeurs
            const u32 avant[2] = {dbd, contexte};
            u32 cbd_avant[8];
            memcpy(cbd_avant, cbd, sizeof cbd);
            const u32 r = p[0] & 0xFFFF, k = n - 1, reste = c->n - (c->pc + 2);
            const auto indice = [&](u32 i) { return i + 1 < reste && p[1 + i] == 0xC0001000u ? p[2 + i] : 0; };
            for (u32 i = 0; i < 8; i++) if (r == 0x318 + 15 * i) cbd[i] = k == 14 || k == 13 || k == 11 ? indice(k) : 0; else if (r == 0x31F + 15 * i && k == 4) cbd[i] = indice(4);
            if (r == 0x10) dbd = k == 8 ? indice(20) : 0;
            if (dbd != avant[0] || memcmp(cbd, cbd_avant, sizeof cbd)) contexte++;
            break;
        }
        case 0x11: if ((p[0] & 15) == 1) base_indirecte = A(p[1] & ~7u, p[2]); break;
        case 0x26: base_index = A(p[0] & ~1u, p[1]); break;
        case 0x2A: type_index = p[0] & 3; break;
        case 0x2F: instances = p[0]; break;
        case 0x27: base_index = A(p[1] & ~1u, p[2]); Dessin(op, p); break;
        case 0x2D: case 0x35: Dessin(op, p); break;
        case 0x13: taille_index = p[0]; break;
        case 0x24: case 0x25: if (n >= 3 && base_indirecte) Indirect(op == 0x25, base_indirecte + p[0], p[1] & 0xFFFF, p[2] & 0xFFFF); break;
        case 0x2C: case 0x38: if (n >= 5 && base_indirecte && p[3] <= 65536) for (u32 i = 0; i < p[3]; i++) Indirect(op == 0x38, base_indirecte + p[0] + (u64)i * (p[4] ? p[4] : op == 0x38 ? 20 : 16), p[1] & 0xFFFF, p[2] & 0xFFFF); break;
        case 0x15: if (p[3] & 1) Calcul(q, graphique, p[0], p[1], p[2]); break;
        case 0x16: NonGere("calcul indirect"); break;
        case 0x47: PoserEtiquette(A(p[1] & ~3u, p[2]), p[2] >> 29, p[3], n > 4 ? p[4] : 0, p[2] >> 24 & 3, q->irq); break;
        case 0x49: PoserEtiquette(A(p[2] & ~3u, p[3]), p[1] >> 29, p[4], n > 5 ? p[5] : 0, p[1] >> 24 & 7, q->irq); break;
        case 0x48:
            if (p[2] >> 29 == 2) PoserEtiquette(A(p[1] & ~3u, p[2]), n > 4 ? 2 : 1, p[3], n > 4 ? p[4] : 0, false, 0);
            else if (p[2] >> 29 == 1) { const u32 m = (p[3] >> 16) * 4; if (const DkGpuAddr g = Gpu(A(p[1] & ~3u, p[2]), m, true); g && m) { Barriere(true); dkCmdBufCopyBuffer(cmd, gpu_gds + (p[3] & 0xFFFF) * 4, g, m); MarquerGpu(A(p[1] & ~3u, p[2]), m, ++seq_ecriture); taches++; } }
            break;
        case 0x46:
            if ((p[0] >> 8 & 15) == 1 && n >= 3) if (u64* z = (u64*)Cpu(A(p[1] & ~7u, p[2]))) for (int i = 0; i < 8; i++) __atomic_store_n(&z[2 * i], 1ull << 63 | mes.images << 20, __ATOMIC_RELEASE); // tout paraît visible
            break;
        case 0x50: Copier(p); break;
        case 0x12: { u32 g[0x300]; memcpy(g, &R[0x2C00], sizeof g); ps4gnm::SetRegDefaults(R), contexte++; memcpy(&R[0x2C00], g, sizeof g); break; }
        default: break;
        }
        switch (op) {
        case 0x3C: if (!ce && !Satisfait(p)) { if (!force) return false; { const u32* m = (const u32*)Cpu(A(p[1] & ~3u, p[2])); const Virtuelle* w = virtuelles.Trouver(A(p[1] & ~3u, p[2])); NonGere("attente abandonnée : adresse 0x%lx, voulu %u (condition %u), en mémoire %u%s", A(p[1], p[2]), p[3], p[0] & 7, m ? *m : 0, w ? ", étiquette en route" : ""); } force = false; }
            if (!ce && q->attente) vidage++, epoque++; // l'envoi reprend : le jeu a pu écrire ses tables pendant l'attente
            break;
        case 0x37: { const u32 v = p[0] >> 8 & 15; if ((v == 1 || v == 2 || v == 5) && n > 3 && !(p[0] >> 16 & 1)) EcrireMemoire(A(p[1] & ~3u, p[2]), p + 3, (n - 3) * 4); break; }
        case 0x33: case 0x3F: c->pc += 1 + n; if (op == 0x3F || ce) Entrer(f, p, !graphique); continue;
        case 0x22: if (const u32* m = (const u32*)Cpu(A(p[0] & ~3u, p[1])); m && !*m) saut = p[n - 1] & 0x3FFF; break;
        case 0x81: if ((p[0] & 0xFFFF) + (n - 1) * 4 <= sizeof constantes) memcpy(constantes + (p[0] & 0xFFFF), p + 1, (n - 1) * 4); break;
        case 0x83: { const u32 k = (p[1] & 0x7FFF) * 4; const u64 a = A(p[2], p[3]); if (k && Contigu(a, k) && (p[0] & 0xFFFF) + k <= sizeof constantes) memcpy(Cpu(a), constantes + (p[0] & 0xFFFF), k), epoque++, rendu_memoire_ecrite(a, k); break; }
        case 0x80: { const u32 k = (p[2] & 0x7FFF) * 4; const u64 a = A(p[0], p[1]); if (k && Contigu(a, k) && (p[3] & 0xFFFF) + k <= sizeof constantes) memcpy(constantes + (p[3] & 0xFFFF), Cpu(a), k); break; }
        case 0x84: q->ce++; break;
        case 0x85: q->dc++; break;
        case 0x86: if (!ce && !force && q->ce <= q->dc) return false; break;
        case 0x88: if (ce && !force && q->ce - q->dc >= p[0]) return false; break;
        default: break;
        }
        f->c[f->p].pc += 1 + n + saut;
    }
    return true;
}

static void ImageFinie() {
    Trace("MARQUE image %lu", mes.images);
    mes.images++;
    for (int i = 0; i < 6; i++) mes.mio[i] = (u32)(octets[i] >> 20);
    Poste::Passer(poste_ici);
    for (int i = 0; i < P_NOMBRE; i++) mes.postes[i] = (float)Ms(poste_t[i]), poste_t[i] = 0;
    const int zcull = reglages[R_ZCULL].valeur;
    { std::lock_guard l(m_files); vues_mes = mes; for (int i = 0; i < R_NOMBRE; i++) if (demandes[i].nom) reglages[i].valeur = demandes[i].valeur, demandes[i].nom = nullptr; }
    const u64 k = mes.images;
    mes = {};
    mes.images = k;
    contexte++;
    if (reglages[R_ZCULL].valeur != zcull) { // se choisit à la création de la file
        AttendreFin();
        dkQueueWaitIdle(file_gpu);
        dkQueueDestroy(file_gpu);
        modele_file.flags = DkQueueFlags_Graphics | DkQueueFlags_Compute | (reglages[R_ZCULL].valeur ? 0 : DkQueueFlags_DisableZcull);
        if (!(file_gpu = dkQueueCreate(&modele_file))) file_perdue = morte = true;
        dkCmdBufClear(ici->c), AjouterMemoire(nullptr, ici->c, 0);
        listes.clear();
        cmd = ici->c;
        DebutEnvoi();
        Oublier();
    }
    ImageDeDessinsSuivante();
    ImageSuivante();
}
static bool Executer(FileJeu* q, Tache* t, bool graphique, bool force) {
    Poste poste(P_PAQUETS);
    PrendreEcrites();
    if (!t->vu) {
        t->vu = true;
        if (!t->suite) {
            vidage++, epoque++;
            if (reglages[R_CACHE_CPU].valeur == 2 && graphique && !t->presente) svcFlushEntireDataCache(), tout_propre = vidage;
        }
    }           // le jeu a pu réécrire ses tables depuis l'envoi d'avant
    if (graphique) {
        for (;;) {
            const bool ce = Avancer(q, &t->ce, true, true, force);
            const u32 avant = q->dc;
            if (Avancer(q, &t->de, true, false, force)) { Avancer(q, &t->ce, true, true, true); break; }
            if (ce || avant == q->dc) return false;
        }
    } else if (!Avancer(q, &t->de, false, false, force)) return false;
    if (t->lecture) PoserEtiquette(t->lecture, 1, t->position, 0, false, 0);
    if (t->presente) {
        while (presents >= 2) Recolter(true);
        ici->atteint = t->atteint, ici->affiche = t->affiche, ici->donnee = t->donnee, ici->image = true;
        Presenter(t->ecran);
        ImageFinie();
    } else if (graphique && taches) Soumettre();
    return true;
}
static bool GpuOccupe() { std::lock_guard l(m_fin); for (auto& p : partis) if (!p->fini) return true; return false; }
static void Boucle(void*) {
    static double cpu;
    u64 progres = 0;                                // dernière tâche finie, toutes files confondues
    u64 creux = 0;                                  // depuis quand il n'y a plus rien à lire
    std::unique_lock l(m_files);
    while (!arret) {
        bool fait = false, reste = false;
        for (int i = 0; i < NFILES; i++) {
            FileJeu* q = &files[i];
            if (q->t.empty()) continue;
            Tache* t = &q->t.front();
            const u64 h = armGetSystemTick();
            const bool force = q->attente && Ms(h - std::max(q->attente, progres)) > (emulateur ? 60000 : 10000) && !GpuOccupe(); // plus personne n'avance, et aucune étiquette n'est en route
            l.unlock();
            attente_ms = 0;
            const bool ok = Executer(q, t, i == GRAPHIQUE, force);
            cpu += Ms(armGetSystemTick() - h) - attente_ms;
            if (ok && t->presente) vues_mes.cpu_ms = cpu, cpu = 0;
            l.lock();
            if (ok) progres = armGetSystemTick();
            if (ok) q->attente = 0, q->t.pop_front(), en_cours--, fait = true;
            else { if (!q->attente || force) q->attente = h; reste = true; }
        }
        if (fait) { creux = 0; continue; }
        const u64 h = armGetSystemTick();
        if (taches && !reste && (!creux || Ms(h - creux) < 0.5)) { // la suite peut encore entrer dans cet envoi : chaque envoi coûte
            if (!creux) creux = h;
            c_reveil.wait_for(l, std::chrono::microseconds(100));
            continue;
        }
        creux = 0;
        l.unlock();
        if (taches) Soumettre();                    // plus rien à lire : ce qui est prêt part, ses étiquettes avec
        Recolter(false);
        l.lock();
        if (!en_cours) { vide = true; if (attendu) c_vide.notify_all(); }
        if (reste) c_reveil.wait_for(l, std::chrono::microseconds(200)); else if (!en_cours && !arret) c_reveil.wait(l, [] { return en_cours || arret || attendu; });
    }
}
static void Ajouter(int f, Tache&& t, u32 irq) { std::lock_guard l(m_files); files[f].irq = irq; files[f].t.push_back(std::move(t)); en_cours++; vide = false; c_reveil.notify_one(); }
static void Remplir(Suite* f, u64 a, u32 mots) { if (a && mots && Contigu(a, mots * 4)) f->p = 0, f->c[0] = {(const u32*)Cpu(a), mots, 0}; }

// ---------------------------------------------------------------- interface
static Thread fil, fil_fin;
static bool OuvrirEcran() {
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_Usage2DEngine | DkImageFlags_HwCompression;
    lm.format = DkImageFormat_RGBA8_Unorm, lm.dimensions[0] = 1280, lm.dimensions[1] = 720;
    DkImageLayout l;
    dkImageLayoutInitialize(&l, &lm);
    const u32 al = dkImageLayoutGetAlignment(&l), n = (dkImageLayoutGetSize(&l) + al - 1) & ~(al - 1);
    DkMemBlock b = Allouer(U_ECRAN, n * 3, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, nullptr, nullptr);
    if (!b) return false;
    const DkImage* p[3];
    for (int i = 0; i < 3; i++) dkImageInitialize(&ecrans[i], &l, b, i * n), p[i] = &ecrans[i];
    DkSwapchainMaker m;
    dkSwapchainMakerDefaults(&m, dev, nwindowGetDefault(), p, 3);
    return (chaine = dkSwapchainCreate(&m)) != nullptr;
}
int rendu_init(const RenduConfig* c) {
    cfg = *c;
#ifdef TRACE
    if (emulateur && access("sdmc:/switch/tlou-suite/tracer.txt", F_OK) == 0) trace_fichier = fopen("sdmc:/switch/tlou-suite/trace.txt", "w"), muet = 0;
    if (FILE* f = emulateur ? fopen("sdmc:/switch/tlou-suite/muet.txt", "r") : nullptr) fscanf(f, "%d %d %d", &muet, &borne_a, &borne_b), fclose(f);
#endif
    DkDeviceMaker dm;
    dkDeviceMakerDefaults(&dm);
    dm.cbDebug = Deboguer;
    if (!(dev = dkDeviceCreate(&dm)) || !OuvrirMemoire()) return -1;
    DkQueueMaker& qm = modele_file;
    dkQueueMakerDefaults(&qm, dev);
    qm.commandMemorySize = 8 << 20, qm.flushThreshold = 1 << 17, qm.perWarpScratchMemorySize = 0x10000, qm.maxConcurrentComputeJobs = 512;
    if (!(file_gpu = dkQueueCreate(&qm))) return -2;
    if (!(bloc_anneau = Allouer(U_ANNEAU, taille_anneau, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, &cpu_anneau, &gpu_anneau)) || !Allouer(U_DIVERS, 4096, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached, (u8**)&reperes, &gpu_reperes)) return -3;
    Commencer();
    OuvrirImages();
    if (!rendu_repli && access("sdmc:/switch/tlou/manquants", F_OK) == 0) rendu_repli = "sdmc:/switch/tlou/manquants";
    if (!OuvrirPack(rendu_pack ? rendu_pack : "sdmc:/switch/tlou/shaders.rnd")) Dire("[rendu] pas de shaders compilés d'avance");
    OuvrirDessins();
    if (!OuvrirEcran()) return -4;
    dkCmdBufBindImageDescriptorSet(cmd, gpu_images, 8192), dkCmdBufBindSamplerDescriptorSet(cmd, gpu_samplers, 1024);
    if (R_FAILED(threadCreate(&fil_fin, Fin, nullptr, nullptr, 1 << 18, 0x2B, cfg.coeur)) || R_FAILED(threadStart(&fil_fin))) return -5;
    if (R_FAILED(threadCreate(&fil, Boucle, nullptr, nullptr, 8 << 20, 0x2C, cfg.coeur)) || R_FAILED(threadStart(&fil))) return -6;
    return file_perdue ? -7 : 0;
}
void rendu_fin(void) {
    rendu_attendre();
    { std::lock_guard l(m_files); arret = true; }
    c_reveil.notify_all();
    threadWaitForExit(&fil), threadClose(&fil);
    { std::lock_guard l(m_fin); }
    c_parti.notify_all();
    threadWaitForExit(&fil_fin), threadClose(&fil_fin);
    if (!file_perdue) dkQueueWaitIdle(file_gpu);
    dkSwapchainDestroy(chaine);
    std::vector<std::pair<u32, std::string>> v;
    for (auto& [s, n] : comptes) v.push_back({n, s});
    std::sort(v.rbegin(), v.rend());
    for (auto& [n, s] : v) Dire("[rendu] %7u x %s", n, s.c_str());
    FermerShaders();
}
void rendu_test_placer(uint64_t a, uint64_t n, void* m) { rendu_attendre(); std::lock_guard l(m_places); Placer(a, n, (u8*)m); }
void rendu_memoire_retiree(uint64_t a, uint64_t n) { rendu_attendre(); std::lock_guard l(m_places); Retirer(a, n); }
void rendu_memoire_ecrite(uint64_t a, uint64_t n) {
    if (!Contigu(a, n)) { for (u64 o = 0; o < n;) { const u64 k = std::min<u64>(n - o, (1u << BLOC) - ((a + o) & ((1u << BLOC) - 1))); if (u8* p = Cpu(a + o)) armDCacheFlush(p, k); o += k; } }
    else armDCacheFlush(Cpu(a), n);
    std::lock_guard l(m_ecrites);
    ecrites.push_back({a, n});
}
void rendu_graphique(uint32_t nombre, const uint64_t* dcb, const uint32_t* dn, const uint64_t* ccb, const uint32_t* cn) {
    for (u32 i = 0; i < nombre; i++) { Tache t; Remplir(&t.de, dcb[i], dn[i] / 4); if (ccb && cn) Remplir(&t.ce, ccb[i], cn[i] / 4); t.suite = i > 0; Ajouter(GRAPHIQUE, std::move(t), 0x40); }
}
void rendu_calcul(const RenduCalcul* c) { Tache t; Remplir(&t.de, c->adresse, c->mots); t.lecture = c->lecture, t.position = c->position; Ajouter((int)c->file, std::move(t), c->tuyau); }
void rendu_ecrans(uint32_t, uint32_t, const RenduEcran*) {}
void rendu_presenter(uint64_t a, void (*atteint)(void*), void (*affiche)(void*), void* d) { Tache t; t.presente = true, t.ecran = a, t.atteint = atteint, t.affiche = affiche, t.donnee = d; Ajouter(GRAPHIQUE, std::move(t), 0x40); }
void rendu_etiquette_changee(void) { c_reveil.notify_one(); }
void rendu_attendre(void) {
    { std::unique_lock l(m_files); attendu++; c_reveil.notify_one(); c_vide.wait(l, [] { return vide; }); attendu--; }
    std::unique_lock l(m_fin);
    c_fin.wait(l, [] { for (auto& p : partis) if (!p->fini) return false; return true; });
}
void rendu_test_pas(bool oui) { pas_a_pas = oui; }
uint32_t rendu_test_pannes(void) { return pannes; }
bool rendu_test_mort(void) { return morte; }
void* rendu_test_fil(void) { return &fil; }
// Le GPU lit et écrit-il bien la mémoire du jeu, et la lit-il à zéro là où rien n'est placé ? `a` : 2 Mio placés et libres. Avant tout envoi du jeu.
bool rendu_test_memoire(uint64_t a) {
    rendu_attendre();
    u32* p = (u32*)Cpu(a);
    static u8* c;
    static DkGpuAddr g;
    if (!c) Allouer(U_DIVERS, 0x4000, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, &c, &g);
    memset(c, 0xAA, 0x4000);
    for (u32 i = 0; i < 0x400; i++) p[i] = i * 0x9E3779B1u;
    armDCacheFlush(p, 0x2000);
    DkCmdBuf avant = cmd;
    DkCmdBuf k = NouveauCmd();
    const DkGpuAddr j = Gpu(a, 1 << 21, true), vide = emulateur ? 0 : gpu_jeu + JEU_TAILLE - (4 << 21);
    if (!j) { Dire("[rendu] bloc non relié au GPU"); return false; }
    dkCmdBufCopyBuffer(k, j, g, 0x1000);              // jeu -> nous
    if (vide) dkCmdBufCopyBuffer(k, vide, g + 0x1000, 0x1000);
    dkCmdBufBarrier(k, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    dkCmdBufCopyBuffer(k, g, j + 0x1000, 0x1000);     // nous -> jeu
    dkCmdBufBarrier(k, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    DkFence f;
    dkQueueSubmitCommands(file_gpu, dkCmdBufFinishList(k));
    dkQueueSignalFence(file_gpu, &f, true);
    dkQueueFlush(file_gpu);
    const DkResult r = dkFenceWait(&f, 5000000000);
    cmd = avant;
    armDCacheFlush(p, 0x2000);
    u32 lu = 0, ecrit = 0, zero = 0;
    for (u32 i = 0; i < 0x400; i++) lu += ((u32*)c)[i] == i * 0x9E3779B1u, ecrit += p[0x400 + i] == i * 0x9E3779B1u, zero += ((u32*)c)[0x400 + i] == 0;
    Dire("[rendu] mémoire partagée : attente %d, file %s, lus %u/1024, écrits %u/1024, zéros hors bloc %u/1024", (int)r, dkQueueIsInErrorState(file_gpu) ? "EN ERREUR" : "bonne", lu, ecrit, zero);
    memset(p, 0, 0x2000);
    armDCacheFlush(p, 0x2000);
    if (r != DkResult_Success) file_perdue = true;
    return r == DkResult_Success && lu == 0x400 && ecrit == 0x400;
}
void rendu_mesures(RenduMesures* m) {
    { std::lock_guard l(m_files); *m = vues_mes; }
    std::lock_guard l(m_fin);
    const u32 i = (u32)m->images - 1;               // l'image finie ; son dernier envoi peut courir encore si on n'a pas attendu
    m->gpu_ms = gpu_images_ms[i % 8].image == i ? gpu_images_ms[i % 8].ms : 0;
}
bool rendu_regler(const char* nom, int v) { std::lock_guard l(m_files); for (int i = 0; i < R_NOMBRE; i++) if (!strcmp(reglages[i].nom, nom)) { demandes[i] = {reglages[i].nom, v}; return true; } return false; }
