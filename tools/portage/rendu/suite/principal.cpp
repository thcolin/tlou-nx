// Rejoue une suite d'images capturée sur le Mac par les seuls appels de rendu.h, mesure, et compare des réglages.
// Fichiers dans sdmc:/switch/tlou-suite/ : suite.tls, shaders.rnd. Résultats : journal.txt, images/.
#include <switch.h>
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "../../rendu.h"
#include "../prive.h"
extern "C" {
#include "gow3_settings.h"
FILE* g_gow3_log_file;
Gow3Settings g_settings;
void gow3_log_flush(void) { if (g_gow3_log_file) fflush(g_gow3_log_file); }
void nx_clock_tick(char* ligne, size_t taille);
unsigned nx_clock_get_mhz(int m);
void nx_clock_set_mhz(int m, unsigned mhz);
u32 __nx_applet_exit_mode = 0;
}
extern bool emulateur;
#define DOSSIER "sdmc:/switch/tlou-suite/"
#define ESSAI 9
#define TITRE "TLOU essai 9"
#define JOURNAL "journal-essai9.txt"
static u64 t_debut;
static double Ms(u64 t) { return t * 1000.0 / armGetSystemTickFreq(); }
// Le journal du fil de rendu attend ici : une écriture sur la carte lui coûterait des centaines de millisecondes.
static Mutex m_journal;
static std::string en_attente;
static void Vidanger() { // m_journal pris
    if (g_gow3_log_file && !en_attente.empty()) fwrite(en_attente.data(), 1, en_attente.size(), g_gow3_log_file), gow3_log_flush(), en_attente.clear();
}
static void Ligne(const char* l, bool ecrire) {
    char t[32];
    snprintf(t, sizeof t, "[%8.2f] ", Ms(armGetSystemTick() - t_debut) / 1000);
    mutexLock(&m_journal);
    en_attente += t, en_attente += l, en_attente += '\n';
    if (ecrire) Vidanger();
    mutexUnlock(&m_journal);
}
static void Dire(const char* f, ...) {
    char b[600];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    Ligne(b, true);
}
// deko3d et libnx s'arrêtent d'eux-mêmes sur une erreur, sans rien dire : on passe avant (option --wrap de l'éditeur de liens).
static void Tomber(const char* quoi, u32 code, void* depuis);
extern "C" {
void _start(void);
void __wrap__ZN2dk6detail10RaiseErrorE8DkResult(int r) { Tomber("deko3d", (u32)r, __builtin_return_address(0)); }
void __wrap_diagAbortWithResult(Result r) { Tomber("libnx", r, __builtin_return_address(0)); }
}
// Une fenêtre du système : elle s'affiche même quand le GPU ne répond plus à l'application.
static void Montrer(const char* etat, const char* phrase) {
    Dire("CONCLUSION : %s. %s", etat, phrase);
    ErrorApplicationConfig c;
    char t[80], l[400];
    snprintf(t, sizeof t, TITRE " : %s", etat);
    snprintf(l, sizeof l, "%s\n\n%s\n\nTu as bien fait, il n'y a rien à relancer. Le journal dit où.", t, phrase);
    if (R_SUCCEEDED(errorApplicationCreate(&c, t, l))) errorApplicationSetNumber(&c, ESSAI), errorApplicationShow(&c);
}
static void Pile(FILE* f, u64 fp) { // décalages à donner tels quels à addr2line, avec l'ELF de cette construction
    for (int i = 0; i < 30 && fp && !(fp & 7); i++) {
        MemoryInfo m;
        u32 p;
        if (R_FAILED(svcQueryMemory(&m, &p, fp)) || !(m.perm & Perm_R)) break;
        fprintf(f, "  +0x%lx\n", ((u64*)fp)[1] - (u64)&_start);
        fp = *(u64*)fp;
    }
    fflush(f);
}
static void Finir(const char* phrase) { // le journal est écrit : l'écran, puis la sortie
    static bool encore;
    if (FILE* f = g_gow3_log_file) g_gow3_log_file = nullptr, fclose(f); // fermé d'abord : le système garde sinon les dernières lignes pour lui
    if (!encore) {
        encore = true;
        ErrorApplicationConfig e;
        char l[400];
        snprintf(l, sizeof l, TITRE " : PLANTAGE\n\n%s\n\nTu as bien fait, il n'y a rien à relancer. Le journal dit où.", phrase);
        if (R_SUCCEEDED(errorApplicationCreate(&e, TITRE " : PLANTAGE", l))) errorApplicationSetNumber(&e, ESSAI), errorApplicationShow(&e);
    }
    svcExitProcess();
}
static FILE* JournalPlantage() { if (!g_gow3_log_file) g_gow3_log_file = fopen(DOSSIER JOURNAL, "a"); Vidanger(); return g_gow3_log_file; }
static void Tomber(const char* quoi, u32 code, void* depuis) {
    char m[160];
    snprintf(m, sizeof m, "%s s'est arrêté lui-même, code 0x%x%s.", quoi, code, rendu_test_pannes() ? ", après une panne du GPU" : "");
    if (FILE* f = JournalPlantage()) fprintf(f, "PLANTAGE : %s\n  +0x%lx\n", m, (u64)depuis - (u64)&_start), Pile(f, (u64)__builtin_frame_address(0));
    Finir(m);
}
extern "C" {
alignas(16) u8 __nx_exception_stack[0x10000];
u64 __nx_exception_stack_size = sizeof __nx_exception_stack;
void __libnx_exception_handler(ThreadExceptionDump* c) {
    static bool encore;
    const u64 base = (u64)&_start;
    if (FILE* f = encore ? nullptr : JournalPlantage()) { // sans le verrou du journal : le fil tombé le tient peut-être
        encore = true;
        fprintf(f, "PLANTAGE : erreur 0x%x, adresse 0x%lx, programme en 0x%lx\n  pc +0x%lx\n  lr +0x%lx\n", c->error_desc, c->far.x, base, c->pc.x - base, c->lr.x - base);
        for (int i = 0; i < 29; i++) fprintf(f, "  x%d %lx%s", i, c->cpu_gprs[i].x, i % 6 == 5 ? "\n" : "");
        fprintf(f, "\n");
        Pile(f, c->fp.x);
    }
    Finir("Le programme s'est arrêté sur une erreur, avant la fin.");
}
}

// ---------------------------------------------------------------- texte : police 16x16 de la console de libnx, page 437
static u32 toile[1280 * 720], bande[2][1280 * 64];
constexpr u32 NOIR = 0xFF000000, BLANC = 0xFFFFFFFF, GRIS = 0xFFB0B0B0, VERT = 0xFF60E060;
static void Rectangle(u32 x, u32 y, u32 l, u32 h, u32 c) { for (u32 j = y; j < std::min(720u, y + h); j++) for (u32 i = x; i < std::min(1280u, x + l); i++) toile[j * 1280 + i] = c; }
static void Texte(u32 x, u32 y, u32 taille, u32 couleur, const char* f, ...) {
    static const struct { u16 u; u8 c; } accents[] = {{0xE9, 0x82}, {0xE8, 0x8A}, {0xEA, 0x88}, {0xE0, 0x85}, {0xE2, 0x83}, {0xE7, 0x87}, {0xEE, 0x8C}, {0xF4, 0x93}, {0xF9, 0x97}, {0xFB, 0x96}, {0xC9, 0x90}};
    char b[256];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    const ConsoleFont& p = consoleGetDefault()->font;
    const u16* g = (const u16*)p.gfx;
    for (const u8* s = (const u8*)b; *s; s++, x += 8 * taille) {
        u32 c = *s;
        if (c >= 0xC0 && s[1]) { const u32 u = (c & 31) << 6 | (*++s & 63); c = '?'; for (auto& q : accents) if (q.u == u) c = q.c; }
        if (c < p.asciiOffset || c >= (u32)p.asciiOffset + p.numChars) continue;
        const u16* d = g + (c - p.asciiOffset) * p.tileHeight;
        for (u32 j = 0; j < p.tileHeight * taille / 2; j++) for (u32 i = 0; i < p.tileWidth * taille / 2; i++)
            if (d[j * 2 / taille] >> (p.tileWidth - 1 - i * 2 / taille) & 1 && x + i < 1280 && y + j < 720) toile[(y + j) * 1280 + x + i] = couleur;
    }
}
static void Bandeau(const char* l1, const char* l2, float f) {
    static int k;
    Rectangle(0, 0, 1280, 64, NOIR);
    Texte(16, 6, 2, BLANC, "%s", l1);
    Texte(16, 30, 2, GRIS, "%s", l2);
    Rectangle(0, 56, (u32)(1280 * std::min(1.f, f)), 8, VERT);
    k ^= 1;
    memcpy(bande[k], toile, sizeof bande[k]);
    rendu_test_bandeau(bande[k], 64);
}

// ---------------------------------------------------------------- la suite
struct Evenement { u32 type; std::vector<u64> d; std::vector<u8> brut; std::vector<std::pair<u64, const u8*>> pages; };
static std::vector<Evenement> evs;
static std::vector<u8*> stock;
static std::unordered_map<u64, u8*> bloc_de;
static u64 mio_places;
static u8* Memoire(u64 a) { auto it = bloc_de.find(a >> 21); return it == bloc_de.end() ? nullptr : it->second + (a & 0x1FFFFF); }
static bool Charger(const char* chemin) {
    FILE* f = fopen(chemin, "rb");
    if (!f) { Dire("fichier absent : %s", chemin); return false; }
    setvbuf(f, nullptr, _IOFBF, 1 << 20);
    u64 t[4];
    std::vector<u64> ad;
    Evenement e{};
    while (fread(t, 8, 4, f) == 4) {
        std::vector<u8> z(t[3]);
        if (fread(z.data(), 1, t[3], f) != t[3]) { Dire("fichier coupé"); break; }
        u8* o = (u8*)malloc(t[2] + 8);
        if (!o) { Dire("plus de mémoire pour la suite"); return false; }
        uLongf n = t[2];
        if (t[2] == t[3]) memcpy(o, z.data(), t[2]); else if (uncompress(o, &n, z.data(), z.size()) != Z_OK) { Dire("bloc illisible"); return false; }
        switch (t[0]) {
        case 100: { // les blocs de 2 Mio qui se suivent sont placés d'un seul tenant
            const u64* b = (const u64*)o;
            const size_t k = t[2] / 8;
            for (size_t i = 0, j; i < k; i = j) {
                for (j = i + 1; j < k && b[j] == b[j - 1] + 1; j++) {}
                u8* m = rendu_test_reserver((j - i) << 21);
                if (!m) { Dire("plus de mémoire pour le jeu"); return false; }
                for (size_t q = i; q < j; q++) bloc_de[b[q]] = m + ((q - i) << 21);
                rendu_test_placer(b[i] << 21, (u64)(j - i) << 21, m);
                mio_places += (j - i) * 2;
            }
            free(o);
            break;
        }
        case 1: ad.assign((const u64*)o, (const u64*)(o + t[2])); free(o); break;
        case 2: stock.push_back(o); for (size_t i = 0; i < ad.size(); i++) e.pages.push_back({ad[i], o + i * 16384}); break;
        default:
            e.type = (u32)t[0];
            if (e.type >= 7) e.brut.assign(o, o + t[2]); else e.d.assign((const u64*)o, (const u64*)(o + t[2]));
            free(o);
            evs.push_back(std::move(e));
            e = {};
        }
    }
    fclose(f);
    return !evs.empty();
}
// Les pages capturées portent déjà les étiquettes que le GPU du Mac avait écrites. Remises telles quelles, elles libéreraient nos
// attentes trop tôt. etiquettes.bin dit quel appel écrit quoi : le mot est remis à zéro quand cet appel part, et la capture n'y touche plus.
struct Etiquette { u64 a; u32 valeur, appel; };                      // bit 31 de l'appel : la valeur est une date
static std::unordered_map<u64, std::vector<Etiquette>> par_page;    // pages de 16 Kio
static std::vector<std::vector<Etiquette>> par_appel;
static void LireEtiquettes(const char* chemin) {
    FILE* f = fopen(chemin, "rb");
    if (!f) { Dire("etiquettes.bin absent : des calculs partiront trop tôt"); return; }
    par_appel.resize(evs.size());
    size_t n = 0;
    for (Etiquette e; fread(&e, sizeof e, 1, f) == 1; n++) if ((e.appel & 0x7FFFFFFF) < evs.size()) par_page[e.a & ~16383ull].push_back(e), par_appel[e.appel & 0x7FFFFFFF].push_back(e);
    fclose(f);
    Dire("%zu écritures du GPU connues, dans %zu pages", n, par_page.size());
}
static void Poser(const Evenement& e) { // seulement ce qui diffère : écrit par l'image d'avant, ou par le tour d'avant
    const u32 ici = (u32)(&e - evs.data());
    for (auto& [a, p] : e.pages) {
        u8* m = Memoire(a);
        if (!m) continue;
        armDCacheFlush(m, 16384);
        if (!memcmp(m, p, 16384)) continue;
        auto it = par_page.find(a);
        if (it == par_page.end()) { memcpy(m, p, 16384), rendu_memoire_ecrite(a, 16384); continue; }
        static u8 garde[4096];                                       // mots que le GPU possède : jamais réécrits, il peut les écrire en ce moment. Une image fait 57 appels, au-delà le jeu a repris la place
        memset(garde, 0, sizeof garde);
        for (auto& t : it->second) if (const u32 w = t.appel & 0x7FFFFFFF; w < ici && ici - w <= 60 && (t.appel >> 31 || ici - w <= 3 || *(const u32*)(p + (t.a - a)) == t.valeur)) garde[(t.a - a) >> 2] = 1;
        bool change = false;
        for (u32 i = 0; i < 4096; i++) if (!garde[i] && ((u32*)m)[i] != ((const u32*)p)[i]) ((u32*)m)[i] = ((const u32*)p)[i], change = true;
        if (change) rendu_memoire_ecrite(a, 16384);
    }
    if (ici < par_appel.size()) for (auto& t : par_appel[ici]) if (!(t.appel >> 31)) if (u8* m = Memoire(t.a)) __atomic_store_n((u32*)m, t.valeur ? 0u : ~0u, __ATOMIC_RELEASE);
}
static u32 depart[2];
static bool EtatInitial() { // registres, constantes et GDS de la capture, par un tampon de commandes à nous
    constexpr u64 A = 0x11F0000000ull;                    // jamais employée par la suite
    u8* m = rendu_test_reserver(2 << 20);
    if (!m) return false;
    bloc_de[A >> 21] = m;
    rendu_test_placer(A, 2 << 20, m);
    if (!rendu_test_memoire(A) && !emulateur) return false;
    u32 *d = (u32*)m, *c = (u32*)(m + (1 << 20)), nd = 0, nc = 0;
    for (auto& e : evs) {
        const u32* r = (const u32*)e.brut.data();
        if (e.type == 7) for (auto& [op, base, n] : {std::tuple<u32, u32, u32>{0x69, 0xA000, 0x400}, {0x76, 0x2C00, 0x300}, {0x79, 0xC000, 0x300}}) { d[nd++] = 0xC0000000 | n << 16 | op << 8, d[nd++] = 0; memcpy(d + nd, r + base, n * 4), nd += n; }
        if (e.type == 8) for (u32 k = 0; k < 4; k++) { c[nc++] = 0xC0000000 | 0x1000 << 16 | 0x81 << 8, c[nc++] = k * 0x4000; memcpy(c + nc, r + k * 0x1000, 0x4000), nc += 0x1000; }
        if (e.type == 9) { memcpy(m + (3 << 19), r, 0x10000); const u64 s = A + (3 << 19); const u32 p[7] = {0xC0000000 | 5 << 16 | 0x50 << 8, 1u << 20, (u32)s, (u32)(s >> 32), 0, 0, 0x10000}; memcpy(d + nd, p, sizeof p), nd += 7; }
    }
    rendu_memoire_ecrite(A, 2 << 20);
    depart[0] = nd * 4, depart[1] = nc * 4;
    return true;
}
// Le jeu reprend une étiquette dès qu'il la voit écrite. Un envoi qui l'attend de nouveau ne doit pas croire l'ancienne valeur.
// Rend le nombre de fois, sur vingt, où l'attente est passée trop tôt.
static int EssaiEtiquettes() {
    constexpr u64 A = 0x11EFE00000ull;                    // jamais employée par la suite
    u8* m = rendu_test_reserver(2 << 20);
    if (!m) return -1;
    rendu_test_placer(A, 2 << 20, m);
    u32 *c = (u32*)m, trop_tot = 0;
    volatile u32 *prete = (volatile u32*)(m + 0x10000), *suite = (volatile u32*)(m + 0x10100);
    const u64 a = A + 0x10000, b = A + 0x10100;
    const auto poser = [](u32* p, u64 x) { const u32 v[6] = {0xC0000000 | 4 << 16 | 0x47 << 8, 0x504, (u32)x, (u32)(x >> 32) | 1u << 29, 1, 0}; memcpy(p, v, 24); return 6; };
    const auto jusqu = [](volatile u32* p, u32 ms) { for (const u64 t = armGetSystemTick(); Ms(armGetSystemTick() - t) < ms && !__atomic_load_n(p, __ATOMIC_ACQUIRE);) svcSleepThread(1000000); return *p; };
    const u32 attendre[7] = {0xC0000000 | 5 << 16 | 0x3C << 8, 0x13, (u32)a, (u32)(a >> 32), 1, ~0u, 10};
    const u32 n1 = poser(c, a) * 4;
    memcpy(c + 256, attendre, 28);
    const u32 n2 = 28 + poser(c + 256 + 7, b) * 4;
    const u64 d1 = A, d2 = A + 1024, rien = 0;
    const u32 zero = 0;
    armDCacheFlush(m, 0x11000);
    for (int i = 0; i < 20; i++) {
        *prete = 0, *suite = 0;
        rendu_graphique(1, &d1, &n1, &rien, &zero);
        if (!jusqu(prete, 2000)) return -2;
        __atomic_store_n(prete, 0u, __ATOMIC_RELEASE);    // le jeu la reprend
        rendu_graphique(1, &d2, &n2, &rien, &zero);
        trop_tot += jusqu(suite, 100);
        __atomic_store_n(prete, 1u, __ATOMIC_RELEASE);
        rendu_etiquette_changee();
        if (!jusqu(suite, 2000)) return -3;
    }
    return trop_tot;
}
static std::atomic<int> en_route;
static u8* releve;
static void Ecrire(const char* nom, const u8* d) {
    const u32 l = 1280, h = 720, n = l * h * 3;
    std::vector<u8> o(54 + n);
    const u32 t[13] = {(u32)o.size(), 0, 54, 40, l, h, 1 | 24 << 16, 0, n, 2835, 2835, 0, 0};
    o[0] = 'B', o[1] = 'M';
    memcpy(&o[2], t, 52);
    for (u32 y = 0; y < h; y++) for (u32 x = 0; x < l; x++) { const u8* p = d + (y * l + x) * 4; u8* q = &o[54 + ((h - 1 - y) * l + x) * 3]; q[0] = p[2], q[1] = p[1], q[2] = p[0]; }
    if (FILE* f = fopen(nom, "wb")) fwrite(o.data(), 1, o.size(), f), fclose(f);
}
static PadState pad;
static bool Continuer() {
    if (!appletMainLoop()) return false;
    padUpdate(&pad);
    if (padGetButtonsDown(&pad) & HidNpadButton_Plus) return false;
    static u64 dernier;
    if (armGetSystemTick() - dernier > 3 * armGetSystemTickFreq()) dernier = armGetSystemTick(), nx_clock_tick(nullptr, 0);
    return true;
}
static bool bloque;                                         // le rendu ne rend plus la main
struct Bilan { const char* nom; double cpu, gpu, cache, pire, attente; u32 n; double postes[P_NOMBRE], envois, barrieres, tables, evitees, etats, tardifs; };
static const char* const noms_postes[P_NOMBRE] = {"attente", "paquets", "shaders", "tables", "état", "liaisons", "sommets", "textures", "cache", "envois"};
// Une fois la suite. `images` : dossier et préfixe des images à garder, ou nul.
static bool Passer(const char* images, int seule, Bilan* b, std::vector<RenduMesures>* detail) {
    int k = 0;
    const u64 dcb = 0x11F0000000ull, ccb = dcb + (1 << 20);
    rendu_graphique(1, &dcb, &depart[0], &ccb, &depart[1]); // chaque tour repart des registres et des constantes de la capture
    for (auto& e : evs) {
        Poser(e);
        const u64* d = e.d.data();
        switch (e.type) {
        case 4: {
            std::vector<u64> da, ca;
            std::vector<u32> dn, cn;
            for (u64 i = 0; i < d[0]; i++) da.push_back(d[1 + 4 * i]), dn.push_back((u32)d[2 + 4 * i]), ca.push_back(d[3 + 4 * i]), cn.push_back((u32)d[4 + 4 * i]);
            rendu_graphique((u32)d[0], da.data(), dn.data(), ca.data(), cn.data());
            break;
        }
        case 5: { const RenduCalcul c{(u32)d[0] % 56, (u32)d[1], d[2], (u32)d[3], d[4], (u32)d[5]}; rendu_calcul(&c); break; }
        case 6: {
            const bool garder = images && (seule < 0 || seule == k);
            if (garder) rendu_test_relever(releve);
            en_route++;
            rendu_presenter(d[0], [](void*) {}, [](void*) { en_route--; }, nullptr);
            const u64 t = armGetSystemTick();       // la capture réécrit les tables du jeu en place : une image à la fois
            while (en_route > 0) { svcSleepThread(200000); if (Ms(armGetSystemTick() - t) > (emulateur ? 3600000 : 300000)) { Dire("image %d : le rendu ne répond plus", k); bloque = true; return false; } }
            if (rendu_test_mort()) return false;
            if (b) b->attente += Ms(armGetSystemTick() - t);
            rendu_attendre();
            RenduMesures m;
            rendu_mesures(&m);
            if (detail) detail->push_back(m), Dire("image %d passée", k);
            if (b && m.images) b->cpu += m.cpu_ms, b->gpu += m.gpu_ms, b->cache += m.cache_ms, b->pire = std::max(b->pire, m.gpu_ms), b->n++, b->envois += m.envois, b->barrieres += m.barrieres, b->tables += m.tables, b->evitees += m.tables_evitees, b->etats += m.etats_evites, b->tardifs += m.sommets_tardifs;
            if (b && m.images) for (int i = 0; i < P_NOMBRE; i++) b->postes[i] += m.postes[i];
            if (garder) { char n[160]; snprintf(n, sizeof n, "%s_%02d.bmp", images, k); Ecrire(n, releve); }
            k++;
            if (!Continuer()) return false;
            break;
        }
        default: break;
        }
    }
    return true;
}
// Profileur : où en est le fil de rendu, toutes les demi-millisecondes. profil.bin : couples (pc, lr) relatifs au programme.
static std::vector<u32> releves;
static std::atomic<bool> profiler;
static void Profiler(void*) {
    Thread* t = (Thread*)rendu_test_fil();
    while (profiler) {
        svcSleepThread(500000);
        ThreadContext c;
        if (releves.size() + 2 > releves.capacity() || R_FAILED(threadPause(t))) continue;
        if (R_SUCCEEDED(threadDumpContext(&c, t))) releves.push_back((u32)(c.pc.x - (u64)&_start)), releves.push_back((u32)(c.lr - (u64)&_start));
        threadResume(t);
    }
}
static bool Profil() {
    static Thread t;
    releves.reserve(1 << 17);
    profiler = true;
    if (R_FAILED(threadCreate(&t, Profiler, nullptr, nullptr, 1 << 16, 0x20, 2)) || R_FAILED(threadStart(&t))) return true;
    bool ok = true;
    for (int i = 0; ok && i < 6; i++) ok = Passer(nullptr, -1, nullptr, nullptr);
    profiler = false;
    threadWaitForExit(&t), threadClose(&t);
    if (FILE* f = fopen(DOSSIER "profil.bin", "wb")) fwrite(releves.data(), 4, releves.size(), f), fclose(f);
    Dire("profil : %zu relevés", releves.size() / 2);
    return ok;
}
struct Essai { const char *nom, *cle; int valeur; const char* cle2; int valeur2; };
static const Essai essais[] = {
    {"réglage par défaut, tissu figé", nullptr, 0, nullptr, 0},
    {"avec le temps par poste", "postes", 1, nullptr, 0},
    {"tissu : 1 pas par image", "tissu", 1, "tissu_pas", 1},
    {"tissu : 2 pas par image", "tissu", 1, "tissu_pas", 2},
    {"tissu : 3 pas, comme le jeu à 30 images/s", "tissu", 1, "tissu_pas", 3},
    {"tissu : 2 pas, une image sur deux", "tissu", 2, "tissu_pas", 2},
    {"avec les effets de fin", "effets", 1, nullptr, 0},
    {"sommets calculés tout de suite, un par un", "directs", 1, nullptr, 0},
    {"cache vidé d'un bloc par le noyau", "cache_cpu", 2, nullptr, 0}, // en dernier : le système peut le refuser
};
static int Defaut(const char* c) { return !strcmp(c, "echelle") ? 750 : !strcmp(c, "textures_mio") ? 220 : !strcmp(c, "cache_cpu") ? 1 : 0; }

int main(int, char**) {
    t_debut = armGetSystemTick();
    mkdir("sdmc:/switch", 0777), mkdir("sdmc:/switch/tlou-suite", 0777), mkdir("sdmc:/switch/tlou-suite/images", 0777);
    g_gow3_log_file = fopen(DOSSIER JOURNAL, "w");
    remove(DOSSIER "panne.txt");
    memset(&g_settings, 0, sizeof g_settings);
    g_settings.cpu_mhz = 1785, g_settings.gpu_mhz = 768, g_settings.mem_mhz = 1600, g_settings.clock_mode = GOW3_CLOCK_PROJECT;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    appletSetAutoSleepDisabled(true), appletSetMediaPlaybackState(true);
    u32 seuls = ~0u;
    if (FILE* f = fopen(DOSSIER "emulateur.txt", "r")) { emulateur = true; if (fscanf(f, "%x", &seuls) != 1) seuls = ~0u; fclose(f); }
    if (!emulateur && appletGetAppletType() != AppletType_Application) { // 2 Gio à prendre : l'album n'en donne que 0,4
        Montrer("PAS LANCÉ", "Pas assez de mémoire : ouvre le menu homebrew en gardant R appuyé pendant le lancement d'un jeu, puis lance " TITRE ".");
        return 0;
    }
    nx_clock_tick(nullptr, 0);
    rendu_pack = DOSSIER "shaders.rnd";
    if (access(DOSSIER "manquants", F_OK) == 0) rendu_repli = DOSSIER "manquants";
    const RenduConfig c{nullptr, nullptr, nullptr, [](u32) {}, [](const char* l) { Ligne(l, false); }, 1};
    int r = rendu_init(&c);
    Dire("rendu_init : %d", r);
    bool ok = !r && (releve = (u8*)malloc(1280 * 720 * 4));
    const u64 a = armGetSystemTick();
    Bandeau("Chargement", "Ne touche à rien : TERMINÉ s'affichera à la fin.", 0);
    if (ok) ok = Charger(DOSSIER "suite.tls");
    Bilan bilans[std::size(essais)] = {};
    u32 en_panne = 0, fautifs = 0;
    if (ok) {
        u32 images = 0;
        size_t pages = 0;
        for (auto& e : evs) { images += e.type == 6; pages += e.pages.size(); }
        Dire("suite chargée en %.1f s : %u images, %zu appels, %zu pages, %lu Mio de mémoire du jeu placés", Ms(armGetSystemTick() - a) / 1000, images, evs.size(), pages, mio_places);
        if (FILE* f = fopen(DOSSIER "reglages.txt", "r")) { // « nom valeur » par ligne, pour essayer sans recompiler
            char n[32];
            for (int v; fscanf(f, "%31s %d", n, &v) == 2;) Dire("réglage %s = %d%s", n, v, rendu_regler(n, v) ? "" : " : inconnu");
            fclose(f);
        }
        LireEtiquettes(DOSSIER "etiquettes.bin");
        if (access(DOSSIER "tomber.txt", F_OK) == 0) diagAbortWithResult(MAKERESULT(359, 1)); // pour vérifier l'écran PLANTAGE
        if (access(DOSSIER "etiquettes-seul", F_OK) == 0) { Dire("étiquettes seules : %d trop tôt sur 20", EssaiEtiquettes()); if (g_gow3_log_file) fclose(g_gow3_log_file), g_gow3_log_file = nullptr; svcExitProcess(); }
        if (const int n = EssaiEtiquettes()) Dire("ÉTIQUETTES : l'attente est passée trop tôt %d fois sur 20", n); else Dire("étiquettes : aucune attente passée trop tôt, sur 20");
        ok = EtatInitial();
        const bool memoire = ok;
        std::vector<RenduMesures> d;
        Bandeau("Premier passage", "Ne touche à rien : TERMINÉ s'affichera à la fin.", 0.05f);
        ok = ok && Passer(DOSSIER "images/premier", -1, nullptr, &d);
        en_panne = rendu_test_pannes();
        for (size_t i = 0; i < d.size(); i++) {
            const RenduMesures& m = d[i];
            Dire("image %zu : processeur %.1f ms (textures %.1f, cache %.1f sur %u Kio), GPU %.1f ms ; %u dessins, %u calculs, %u lots, sommets %u remis %u lancés ; %u barrières, %u trous, %u envois, %u copies de tables ; textures %u neuves %u changées %u sorties %u réduites ; %u shaders absents",
                 i, m.cpu_ms, m.textures_ms, m.cache_ms, m.octets_vides_kio, m.gpu_ms, m.dessins, m.calculs, m.lots, m.sommets_remis, m.sommets_lances, m.barrieres, m.trous, m.envois, m.copies_tables, m.textures_neuves, m.textures_changees, m.textures_sorties, m.textures_reduites, m.shaders_absents);
        }
        if (!d.empty()) { const RenduMesures& m = d.back(); Dire("MÉMOIRE du rendu : anneau %u, textures %u, surfaces %u, code %u, divers %u, écran %u : %u Mio", m.mio[0], m.mio[1], m.mio[2], m.mio[3], m.mio[4], m.mio[5], m.mio[0] + m.mio[1] + m.mio[2] + m.mio[3] + m.mio[4] + m.mio[5]); }
        if (memoire && en_panne && !bloque && !rendu_test_mort()) { // un second passage, travail par travail, nomme les fautifs ; ils ne se lancent plus ensuite
            Dire("%u pannes au premier passage : second passage, travail par travail", en_panne);
            Bandeau("Le GPU s'est arrêté : recherche du travail fautif", "Ne touche à rien, c'est prévu. TERMINÉ s'affichera à la fin.", 0.08f);
            rendu_test_pas(true);
            ok = Passer(DOSSIER "images/pas", -1, nullptr, nullptr);
            rendu_attendre(), rendu_test_pas(false);
            fautifs = rendu_test_pannes() - en_panne;
            Dire("%u travaux fautifs, écartés pour la suite", fautifs);
        }
        const int tours = emulateur ? 1 : 6;
        for (size_t e = 0; ok && e < std::size(essais); e++) {
            if (!(seuls >> e & 1)) continue;
            const Essai& x = essais[e];
            char l1[160];
            snprintf(l1, sizeof l1, "Essai %zu sur %zu : %s", e + 1, std::size(essais), x.nom);
            Bandeau(l1, "Ne touche à rien : TERMINÉ s'affichera à la fin.", (e + 1.f) / (std::size(essais) + 1));
            if (x.cle) rendu_regler(x.cle, x.valeur);
            if (x.cle2) rendu_regler(x.cle2, x.valeur2);
            ok = Passer(nullptr, -1, nullptr, nullptr); // les surfaces se remplissent
            if (!ok) break;
            char n[96];
            snprintf(n, sizeof n, DOSSIER "images/essai%02zu", e + 1);
            ok = Passer(n, emulateur ? -1 : 5, nullptr, nullptr);
            Bilan& b = bilans[e];
            for (int t = 0; ok && t < tours; t++) ok = Passer(nullptr, -1, &b, nullptr);
            b.nom = x.nom;
            if (b.n) b.cpu /= b.n, b.gpu /= b.n, b.cache /= b.n;
            RenduMesures m;
            rendu_mesures(&m);
            Dire("RÉSULTAT %2zu %-50s GPU %6.2f ms (pire %6.2f), processeur %6.2f dont cache %5.2f ; %u Mio ; %u tissus par image ; horloges %u/%u/%u", e + 1, x.nom, b.gpu, b.pire, b.cpu, b.cache, m.mio[0] + m.mio[1] + m.mio[2] + m.mio[3] + m.mio[4] + m.mio[5], m.tissus, nx_clock_get_mhz(0), nx_clock_get_mhz(1), nx_clock_get_mhz(2));
            if (b.n && x.cle && !strcmp(x.cle, "postes")) {
                std::string l;
                char k[60];
                for (int i = 1; i < P_NOMBRE; i++) snprintf(k, sizeof k, "%s%s %.1f", i > 1 ? ", " : "", noms_postes[i], b.postes[i] / b.n), l += k;
                Dire("   processeur par poste, ms : %s ; par image : %.0f envois, %.0f barrières, %.0f tables lues et %.0f reprises, %.0f états repris, %.0f sommets lancés trop tard", l.c_str(), b.envois / b.n, b.barrieres / b.n, b.tables / b.n, b.evitees / b.n, b.etats / b.n, b.tardifs / b.n);
            }
            if (!e && ok) ok = Profil();                // tôt : un plantage plus loin ne le perd pas
            if (x.cle) rendu_regler(x.cle, Defaut(x.cle));
            if (x.cle2) rendu_regler(x.cle2, Defaut(x.cle2));
        }
    }
    char fin[300];
    const u32 pannes = r ? 0 : rendu_test_pannes();
    if (r) snprintf(fin, sizeof fin, "Le rendu n'a pas démarré (%d).", r);
    else if (bloque || rendu_test_mort()) snprintf(fin, sizeof fin, "Le GPU s'est arrêté %u fois et n'a pas repris.", pannes);
    else if (!ok) snprintf(fin, sizeof fin, evs.empty() ? "Le fichier suite.tls manque ou est abîmé." : "Arrêté avant la fin, %u pannes du GPU.", pannes);
    else if (pannes) snprintf(fin, sizeof fin, "Allé au bout. Le GPU s'est arrêté %u fois, %u travaux fautifs trouvés.", pannes, fautifs);
    else snprintf(fin, sizeof fin, "Tout est passé, sans aucune panne du GPU.");
    if (r || bloque || rendu_test_mort()) { Montrer("ARRÊTÉ AVANT LA FIN", fin); if (g_gow3_log_file) fclose(g_gow3_log_file); svcExitProcess(); }
    Dire(ok ? "TERMINÉ" : "ARRÊTÉ AVANT LA FIN");
    Dire("CONCLUSION : %s", fin);
    Rectangle(0, 0, 1280, 720, NOIR);
    Rectangle(0, 0, 1280, 120, ok ? 0xFF207020 : 0xFF204080);
    if (ok) Texte(104, 36, 6, BLANC, "TERMINÉ, appuie sur +"); else Texte(56, 36, 6, BLANC, "ARRÊTÉ, appuie sur +");
    Texte(60, 136, 2, BLANC, "%s", fin);
    Texte(60, 158, 2, GRIS, TITRE " : tu as bien fait, il n'y a rien à relancer.");
    Texte(60, 190, 2, GRIS, "ms par image                                       GPU   processeur");
    for (size_t e = 0; e < std::size(essais); e++) if (bilans[e].n) { Texte(60, 220 + e * 32, 2, BLANC, "%2zu", e + 1); char s[200]; snprintf(s, sizeof s, "%s", essais[e].nom); Texte(110, 220 + e * 32, 2, BLANC, "%s", s); Texte(860, 220 + e * 32, 2, VERT, "%6.1f   %6.1f", bilans[e].gpu, bilans[e].cpu); }
    if (!r) {
        rendu_test_bandeau(toile, 720);
        for (int i = 0; !emulateur || i < 3; i++) {
            if (!i) rendu_test_relever(releve);
            en_route++;
            rendu_presenter(0, [](void*) {}, [](void*) { en_route--; }, nullptr);
            rendu_attendre();
            if (!i) Ecrire(DOSSIER "images/fin.bmp", releve);
            svcSleepThread(16000000);
            if (!Continuer()) break;
        }
        rendu_fin();
    }
    Dire("sortie");
    if (g_gow3_log_file) fclose(g_gow3_log_file);
    g_gow3_log_file = nullptr;
    return 0;
}
