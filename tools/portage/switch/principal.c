// SPDX-License-Identifier: GPL-2.0-or-later
// Le programme de la Switch : journal sur la carte SD, état à l'écran en français, rapport de plantage, manette.
#include "portage_compat.h"
#undef read
#undef write
#undef fread
#undef pthread_create
#include "portage_compat.h"
#include "memoire.h"
#include "paquet.h"
#undef open
#undef close
#undef stat
#undef rename
#undef access
#undef ftruncate
#undef fopen
#undef fclose
#include "rendu.h"
#include <switch.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <sys/iosupport.h>
#include "gow3_settings.h"
#ifdef RENDU_DIRECT
#include "rendu/prive.h"
#endif
#include "ps4_pad.h"

#ifdef RENDU_DIRECT
#define MODE "(rendu en direct)"
#else
#define MODE "(rendu vide)"
#endif
#define DOSSIER "sdmc:/switch/tlou/"
int portage_demarrer(int argc, char **argv);
void portage_reparer(const char *dossier);
extern const char *volatile portage_etape;
extern _Atomic uint64_t portage_lus, portage_lectures;
extern volatile uint64_t g_ps4_videoout_flip_count;

// ---- journal : chaque ligne reçoit son heure ; un fil les écrit cinq fois par seconde
static char tampon[1 << 18];
static size_t ecrits_t, lus_t;
static bool debut_ligne = true;
static Mutex verrou_journal;
static FsFile journal;
static FsFileSystem *carte;
static s64 place;
static uint64_t depart, perdus;
static const devoptab_t *ecran;
static char derniere[160];

static double secondes(void) { return (double)armTicksToNs(armGetSystemTick() - depart) / 1e9; }
static void ranger(const char *p, size_t n) {
    if (ecrits_t - lus_t + n > sizeof tampon) { perdus += n; return; }
    for (size_t i = 0; i < n; i++) tampon[(ecrits_t + i) & (sizeof tampon - 1)] = p[i];
    ecrits_t += n;
}
static ssize_t noter(struct _reent *r, void *fd, const char *p, size_t n) {
    (void)r; (void)fd;
    mutexLock(&verrou_journal);
    for (size_t i = 0; i < n;) {
        if (debut_ligne) { char h[24]; ranger(h, (size_t)snprintf(h, sizeof h, "%8.3f ", secondes())); }
        const char *f = memchr(p + i, '\n', n - i);
        const size_t k = f ? (size_t)(f - p) + 1 - i : n - i;
        ranger(p + i, k);
        if (f && k > 8 && k < sizeof derniere) { memcpy(derniere, p + i, k - 1); derniere[k - 1] = 0; }
        debut_ligne = f != NULL;
        i += k;
    }
    mutexUnlock(&verrou_journal);
    return (ssize_t)n;
}
static const devoptab_t sortie_journal = {.name = "journal", .write_r = noter};
static void vider(void) {
    static Mutex seul;
    static char bloc[1 << 15];
    mutexLock(&seul);
    bool ecrit = false;
    for (;;) {
        mutexLock(&verrou_journal);
        size_t n = ecrits_t - lus_t;
        if (n > sizeof bloc) n = sizeof bloc;
        for (size_t i = 0; i < n; i++) bloc[i] = tampon[(lus_t + i) & (sizeof tampon - 1)];
        lus_t += n;
        mutexUnlock(&verrou_journal);
        if (!n) break;
        if (R_SUCCEEDED(fsFileWrite(&journal, place, bloc, n, FsWriteOption_Flush))) place += (s64)n;
        ecrit = true;
    }
    if (ecrit && carte) fsFsCommit(carte);
    mutexUnlock(&seul);
}
static void fil_journal(void *x) { (void)x; for (;;) { vider(); svcSleepThread(200000000ll); } }

// ---- fin : le fil fautif s'endort, le fil principal affiche pourquoi
static const char *volatile fin;
static char raison[512], conclusion[200];
__attribute__((noreturn)) static void terminer(const char *f, ...) {
    va_list a;
    if (!fin) {
        va_start(a, f);
        vsnprintf(raison, sizeof raison, f, a);
        va_end(a);
        printf("\n[fin] %s\n", raison);
        fin = raison;
    }
    for (;;) svcSleepThread(1000000000ll);
}
// Avant sa première image, le jeu cherche les archives de tous ses niveaux, et il lit d'avance des morceaux dont le titre se passe.
// Ensuite, une archive absente est celle du niveau choisi : ne pas lui rendre du vide.
void portage_manque(const char *fichier, bool absent) {
    if (g_ps4_videoout_flip_count < (absent ? 1 : 600)) return;
    terminer("la suite demande des données qui ne sont pas encore sur la carte (%s). Cette version s'arrête au menu, ce n'est pas une panne.", fichier);
}
void __wrap_abort(void) { terminer("le moteur s'est arrêté de lui-même (abort), étape « %s »", portage_etape); __builtin_unreachable(); }
void __wrap__exit(int c) { terminer("le programme a demandé à finir, code %d", c); __builtin_unreachable(); }
void __wrap_exit(int c) { terminer("le programme a demandé à finir, code %d", c); __builtin_unreachable(); }

extern char _start[];
extern char __bss_start__[];
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof __nx_exception_stack;
extern _Thread_local GuestContext *g_current_ctx;
static void adresse_code(const char *nom, uint64_t a) {
    const uint64_t d = (uint64_t)_start;
    if (a >= d && a < (uint64_t)__bss_start__) printf("[plantage] %s = 0x%lx, ELF 0x%lx\n", nom, a, a - d);
    else printf("[plantage] %s = 0x%lx, hors du programme\n", nom, a);
}
void __libnx_exception_handler(ThreadExceptionDump *e) {
    char n[16];
    printf("\n[plantage] type 0x%x, esr 0x%x, adresse fautive 0x%lx, fil « ", e->error_desc, e->esr, e->far.x);
    portage_nom(n, sizeof n);
    printf("%s », étape « %s »\n", n, portage_etape);
    if (portage_base && e->far.x - (uint64_t)portage_base < PORTAGE_ESPACE)
        printf("[plantage] adresse du jeu 0x%lx ; blocs placés %u sur %u, %lu refus, dernière erreur 0x%x à 0x%lx\n", e->far.x - (uint64_t)portage_base,
               portage_memoire.places, portage_memoire.reserve, portage_memoire.refus, portage_memoire.erreur, portage_memoire.adresse);
    adresse_code("pc", e->pc.x);
    adresse_code("lr", e->lr.x);
    for (int i = 0; i < 29; i += 4)
        printf("[plantage] x%-2d %016lx %016lx %016lx %016lx\n", i, e->cpu_gprs[i].x, i + 1 < 29 ? e->cpu_gprs[i + 1].x : 0, i + 2 < 29 ? e->cpu_gprs[i + 2].x : 0, i + 3 < 29 ? e->cpu_gprs[i + 3].x : 0);
    printf("[plantage] sp %016lx fp %016lx\n", e->sp.x, e->fp.x);
    uint64_t f = e->fp.x;
    for (int i = 0; i < 40 && f && !(f & 7); i++) {
        MemoryInfo m;
        u32 p;
        if (R_FAILED(svcQueryMemory(&m, &p, f)) || !(m.perm & Perm_R)) break;
        snprintf(n, sizeof n, "appel %d", i);
        adresse_code(n, ((uint64_t *)f)[1]);
        const uint64_t s = ((uint64_t *)f)[0];
        if (s <= f) break;
        f = s;
    }
    if (g_current_ctx) printf("[plantage] jeu : rip 0x%lx, rsp 0x%lx, rdi 0x%lx, rsi 0x%lx\n", g_current_ctx->rip, g_current_ctx->rsp, g_current_ctx->rdi, g_current_ctx->rsi);
    vider();
    terminer("plantage en 0x%lx, étape « %s » : voir journal.txt", e->pc.x - (uint64_t)_start, portage_etape);
}

void portage_decrire_jeu(void);
// Blocage : où en est chaque fil. pc puis adresses de retour, en décalage dans l'ELF (sym.sh les nomme).
static bool lisible(uint64_t a) { MemoryInfo m; u32 p; return R_SUCCEEDED(svcQueryMemory(&m, &p, a)) && (m.perm & Perm_R); }
static void decrire_fils(void) {
    printf("[blocage] état des fils\n");
    portage_decrire_jeu();
    svcSleepThread(1000000000ll);
    portage_decrire_jeu();
    if (portage_emulateur) return; // Ryujinx ne rend pas toujours la main sur une pause
    for (size_t i = 0; i < 96; i++) {
        Thread *f = portage_fils[i].fil;
        ThreadContext c;
        char l[512];
        uint64_t v[14];
        int n = 0, k;
        if (!f || R_FAILED(threadPause(f))) continue;
        if (R_SUCCEEDED(threadDumpContext(&c, f))) {
            v[n++] = c.pc.x; v[n++] = c.lr;
            for (uint64_t a = c.fp; n < 14 && a && !(a & 7) && lisible(a);) { v[n++] = ((uint64_t *)a)[1]; const uint64_t s = ((uint64_t *)a)[0]; if (s <= a) break; a = s; }
        }
        threadResume(f);
        k = snprintf(l, sizeof l, "[blocage] %-20.20s", portage_fils[i].nom ? portage_fils[i].nom : "?");
        for (int j = 0; j < n && k < 480; j++) k += snprintf(l + k, sizeof l - (size_t)k, v[j] - (uint64_t)_start < 0x10000000 ? " 0x%lx" : " (0x%lx)", v[j] - (uint64_t)_start < 0x10000000 ? v[j] - (uint64_t)_start : v[j]);
        printf("%s\n", l);
    }
}

// ---- manette
typedef struct { uint32_t boutons; uint8_t lx, ly, rx, ry, l2, r2; } EtatManette;
static PadState pad;
static Mutex verrou_pad;
static uint8_t axe(int v) { v = 128 + v * 127 / 32767; return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); }
void portage_manette_fichier(EtatManette *e);
void portage_manette(EtatManette *e) {
    static const struct { u64 nx; uint32_t ps; } t[] = {
        {HidNpadButton_B, ORBIS_PAD_BUTTON_CROSS}, {HidNpadButton_A, ORBIS_PAD_BUTTON_CIRCLE}, {HidNpadButton_Y, ORBIS_PAD_BUTTON_SQUARE},
        {HidNpadButton_X, ORBIS_PAD_BUTTON_TRIANGLE}, {HidNpadButton_L, ORBIS_PAD_BUTTON_L1}, {HidNpadButton_R, ORBIS_PAD_BUTTON_R1},
        {HidNpadButton_ZL, ORBIS_PAD_BUTTON_L2}, {HidNpadButton_ZR, ORBIS_PAD_BUTTON_R2}, {HidNpadButton_StickL, ORBIS_PAD_BUTTON_L3},
        {HidNpadButton_StickR, ORBIS_PAD_BUTTON_R3}, {HidNpadButton_Plus, ORBIS_PAD_BUTTON_OPTIONS}, {HidNpadButton_Up, ORBIS_PAD_BUTTON_UP},
        {HidNpadButton_Down, ORBIS_PAD_BUTTON_DOWN}, {HidNpadButton_Left, ORBIS_PAD_BUTTON_LEFT}, {HidNpadButton_Right, ORBIS_PAD_BUTTON_RIGHT}};
    mutexLock(&verrou_pad);
    padUpdate(&pad);
    const u64 b = padGetButtons(&pad);
    const HidAnalogStickState g = padGetStickPos(&pad, 0), d = padGetStickPos(&pad, 1);
    mutexUnlock(&verrou_pad);
    // MOINS seul : le pavé tactile, au relâchement. MOINS avec une autre touche est pour le programme : le jeu ne voit ni l'une ni l'autre.
    static bool tenu, compose;
    static u64 jusque;
    if (b & HidNpadButton_Minus) { tenu = true; compose |= (b & ~(u64)HidNpadButton_Minus & 0xFFFF) != 0; return; }
    if (tenu) { if (!compose) jusque = armGetSystemTick() + armNsToTicks(100000000); tenu = compose = false; }
    if (armGetSystemTick() < jusque) e->boutons |= ORBIS_PAD_BUTTON_TOUCH_PAD;
    if (portage_emulateur) portage_manette_fichier(e);
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) if (b & t[i].nx) e->boutons |= t[i].ps;
    e->lx = axe(g.x); e->ly = axe(-g.y); e->rx = axe(d.x); e->ry = axe(-d.y);
}

// ---- écran
Gow3Settings g_settings = {.cpu_mhz = 1785, .gpu_mhz = 460, .mem_mhz = 1600, .clock_mode = GOW3_CLOCK_PROJECT};
FILE *g_gow3_log_file;
void gow3_log_flush(void) {}
void nx_clock_tick(char *ligne, size_t taille);
unsigned nx_clock_get_mhz(int m);

// La police de la console de libnx suit la page de code 437 : un octet par lettre, sur place.
static size_t en_437(char *l) {
    static const struct { uint16_t u; uint8_t c; } t[] = {{0xE9, 0x82}, {0xE8, 0x8A}, {0xEA, 0x88}, {0xEB, 0x89}, {0xE0, 0x85}, {0xE2, 0x83}, {0xE7, 0x87}, {0xEE, 0x8C}, {0xEF, 0x8B},
        {0xF4, 0x93}, {0xF9, 0x97}, {0xFB, 0x96}, {0xC9, 0x90}, {0xC0, 'A'}, {0xCA, 'E'}, {0xAB, 0xAE}, {0xBB, 0xAF}, {0xB0, 0xF8}, {0xA0, ' '}};
    uint8_t *o = (uint8_t *)l;
    for (const uint8_t *s = (const uint8_t *)l; *s; s++) {
        uint8_t c = *s;
        if (c >= 0xC0) {
            const uint16_t u = (uint16_t)((c & 31) << 6 | (s[1] & 63));
            const bool deux = c < 0xE0;
            while ((s[1] & 0xC0) == 0x80) s++;
            c = '?';
            for (size_t i = 0; deux && i < sizeof t / sizeof *t; i++) if (t[i].u == u) c = t[i].c;
        }
        *o++ = c;
    }
    *o = 0;
    return (size_t)(o - (uint8_t *)l);
}
static bool console = true; // avec le rendu en direct, l'écran est au jeu entre le lancement et la fin
static void afficher(const char *f, ...) {
    char l[256];
    if (!console) return;
    va_list a;
    va_start(a, f);
    const int n = vsnprintf(l, sizeof l, f, a);
    va_end(a);
    (void)n;
    ecran->write_r(_REENT, NULL, l, en_437(l));
}
#ifdef RENDU_DIRECT
extern bool emulateur; // de la bibliothèque de rendu
static volatile bool rendu_ferme;
static void fermer_rendu(void *x) { (void)x; rendu_fin(); rendu_ferme = true; }
static void ouvrir_console(void) { // la fermeture peut attendre un GPU qui ne répond plus : le programme, lui, doit pouvoir se quitter
    static Thread t;
    if (R_FAILED(threadCreate(&t, fermer_rendu, NULL, NULL, 0x10000, 0x2c, -2)) || R_FAILED(threadStart(&t))) return;
    for (int i = 0; i < 50 && !rendu_ferme; i++) svcSleepThread(100000000ll);
    if (!rendu_ferme) { printf("[fin] le rendu ne se ferme pas : l'écran reste noir, PLUS quitte\n"); return; }
    consoleInit(NULL); // l'appareil d'écriture reste celui du premier appel
    console = true;
}
#endif
#ifdef RENDU_DIRECT
// L'état, sur une ligne en haut de l'image. Deux toiles : la bibliothèque lit celle qu'on lui a donnée.
#define HAUT 20
static bool etat_visible = true;
static void ligne(uint32_t *t, int large, int haut, int x0, int y0, int demi, const char *l, size_t n, uint32_t couleur) { // demi 1 : 8 pixels de large, 2 : 16
    const ConsoleFont *p = &consoleGetDefault()->font;
    for (size_t i = 0; i < n; i++) {
        const int c = (uint8_t)l[i] - p->asciiOffset;
        if (c < 0 || c >= p->numChars) continue;
        const uint16_t *d = (const uint16_t *)p->gfx + c * p->tileHeight;
        for (int y = 0; y < 16; y++) for (int x = 0; x < 8 * demi; x++) {
            const int X = x0 + (int)i * 8 * demi + x, Y = y0 + y;
            if (X < large && Y < haut && d[y] >> (p->tileWidth - 1 - x * 2 / demi) & 1) t[Y * large + X] = couleur;
        }
    }
}
static void bandeau(const char *texte, uint32_t couleur) {
    static uint32_t toiles[2][1280 * HAUT];
    static int k;
    char l[256];
    if (!texte) { rendu_test_bandeau(NULL, 0); return; }
    snprintf(l, sizeof l, "%s", texte);
    const size_t n = en_437(l);
    uint32_t *t = toiles[k ^= 1];
    for (size_t i = 0; i < 1280 * HAUT; i++) t[i] = 0xFF000000;
    ligne(t, 1280, HAUT, 8, 2, 1, l, n < 158 ? n : 158, couleur);
    rendu_test_bandeau(t, HAUT);
}
// L'écran de fin passe par le rendu, encore ouvert ; faux si l'image n'arrive pas en 5 s.
static volatile bool fin_montree;
static void rien(void *x) { (void)x; }
static void montree(void *x) { (void)x; fin_montree = true; }
static bool ecran_fin(void) {
    static uint32_t toile[1280 * 720];
    char texte[1024];
    if (rendu_test_mort()) return false;
    for (size_t i = 0; i < 1280 * 720; i++) toile[i] = 0xFF000000;
    snprintf(texte, sizeof texte, "ARRÊT\n\n%s\n\n%s\n\nLe journal est dans /switch/tlou/journal.txt.\nAppuyer sur PLUS pour quitter.", raison, conclusion);
    en_437(texte);
    int y = 96;
    for (const char *s = texte; *s; y += 28) {               // 72 lettres par ligne, coupées à un espace
        size_t n = strcspn(s, "\n");
        if (n > 72) { n = 72; while (n && s[n] != ' ') n--; if (!n) n = 72; }
        ligne(toile, 1280, 720, 64, y, 2, s, n, y == 96 ? 0xFF6060FF : 0xFFFFFFFF);
        s += n;
        if (*s == ' ' || *s == '\n') s++;
    }
    rendu_test_bandeau(toile, 720);
    rendu_presenter(0, rien, montree, NULL);
    for (int i = 0; i < 50 && !fin_montree; i++) svcSleepThread(100000000ll);
    printf("[fin] écran de fin %s\n", fin_montree ? "affiché" : "refusé par le rendu, passage à la console");
    return fin_montree;
}
#endif
static bool existe(const char *p) { struct stat s; return !stat(p, &s); }

static void conclure(double s, uint64_t images, uint64_t titre) {
    static bool faite;
    if (faite) return;
    faite = true;
    if (!images) snprintf(conclusion, sizeof conclusion, "Conclusion : le moteur n'a présenté aucune image en %d min %02d s.", (int)s / 60, (int)s % 60);
    else if (!titre) snprintf(conclusion, sizeof conclusion, "Conclusion : le moteur a démarré, avec %lu images en %d min %02d s.", images, (int)s / 60, (int)s % 60);
    else snprintf(conclusion, sizeof conclusion, "Conclusion : le moteur a tenu %d min %02d s après sa 1200e image, %lu images en tout.", (int)(s - (double)titre) / 60, (int)(s - (double)titre) % 60, images);
    if (fin) printf("[fin] raison : %s\n", raison);
    printf("[fin] %s Mémoire au plus : %u Mio.\n", conclusion, portage_memoire.maximum * 2);
}
static void montrer_pose(const char *f, uint64_t fait, uint64_t total) {
    afficher("\x1b[3;1HPremière fois : les fichiers du jeu se mettent en place.\n%lu Mio sur %lu, %.60s\x1b[K\n", fait >> 20, total >> 20, f);
    consoleUpdate(NULL);
}

int main(int argc, char **argv) {
    static Thread t;
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    appletSetAutoSleepDisabled(true);
    depart = armGetSystemTick();
    ecran = devoptab_list[STD_OUT];
    afficher("TLOU essai 9 : démarrage du moteur " MODE "\n\n");
    carte = fsdevGetDeviceFileSystem("sdmc");
    remove(DOSSIER "journal-precedent.txt");
    rename(DOSSIER "journal.txt", DOSSIER "journal-precedent.txt");
    Result rc = carte ? fsFsCreateFile(carte, "/switch/tlou/journal.txt", 0, 0) : 1;
    rc = carte ? fsFsOpenFile(carte, "/switch/tlou/journal.txt", FsOpenMode_Write | FsOpenMode_Append, &journal) : rc;
    if (R_SUCCEEDED(rc)) {
        devoptab_list[STD_OUT] = devoptab_list[STD_ERR] = &sortie_journal;
        if (R_SUCCEEDED(threadCreate(&t, fil_journal, NULL, NULL, 0x8000, 0x2b, -2))) threadStart(&t);
        printf("[portage] TLOU essai 9 " MODE ", moteur construit le " __DATE__ " " __TIME__ "\n");
    }
    chdir(DOSSIER);
    portage_emulateur = existe(DOSSIER "emulateur.txt");
    if (portage_emulateur) printf("[portage] émulateur : mémoire placée à l'allocation\n");
    const bool memoire = portage_espace() != NULL; // avant de poser le paquet, qui prend des minutes
    s64 libre = 0;
    const Result rl = carte ? fsFsGetFreeSpace(carte, "/", &libre) : 1;
    printf("[carte] place libre : %ld Mio (0x%x)\n", libre >> 20, rl);
    // si le système ne sait pas le dire, l'écriture elle-même dira qu'il manque de la place
    const int paquet = !memoire ? 0 : paquet_poser(DOSSIER, R_SUCCEEDED(rl) ? (uint64_t)libre : UINT64_MAX, montrer_pose, raison, sizeof raison);
    const char *manque = NULL;
    static const char *const fichiers[] = {DOSSIER "guest_image.bin", DOSSIER "jeu/build/ps4/main/core.psarc", DOSSIER "jeu/build/ps4/main/common.psarc",
                                           DOSSIER "jeu/build/ps4/main/bin.psarc", DOSSIER "jeu/patch.psarc", DOSSIER "jeu/sce_sys/param.sfo"};
    for (size_t i = 0; i < sizeof fichiers / sizeof *fichiers && !manque; i++) if (!existe(fichiers[i])) manque = fichiers[i];
    if (!memoire) { snprintf(raison, sizeof raison, "%s", portage_refus); fin = raison; }
    else if (paquet < 0) fin = raison;
    else if (manque) { snprintf(raison, sizeof raison, "fichier absent : %s", manque); fin = raison; }
    else if (R_FAILED(rc)) { snprintf(raison, sizeof raison, "journal impossible à créer (0x%x)", rc); fin = raison; }
    else {
        nx_clock_tick(NULL, 0);
        printf("[paquet] %s\n", paquet ? "posé" : "absent, fichiers entiers");
        printf("[portage] processeur %u MHz, mémoire %u MHz, système %u.%u.%u\n", nx_clock_get_mhz(0), nx_clock_get_mhz(2),
               HOSVER_MAJOR(hosversionGet()), HOSVER_MINOR(hosversionGet()), HOSVER_MICRO(hosversionGet()));
        setenv("PS4_APP_DIR", DOSSIER "jeu", 1);
        setenv("PS4RECOMP_DATA_DIR", DOSSIER "donnees", 1);
        setenv("PS4_LANG", "fr", 1);
        setenv("PS4_NO_DIALOGS", "1", 1);
        setenv("PS4_SAVEDATA_DIALOG", "auto", 1);
        setenv("PS4_AUDIO_NULL", "1", 1);
        setenv("PS4_NEO_MODE", "0", 1);
        setenv("PS4_NO_PHYS_ALIAS", "1", 1);
#ifdef RENDU_DIRECT
        emulateur = portage_emulateur;
        rendu_regler("tissu", 0); // son coût monte avec la durée de l'image
        printf("[portage] rendu en direct : l'écran passe au jeu\n");
        consoleUpdate(NULL);
        svcSleepThread(1500000000ll);
        consoleExit(NULL);
        console = false;
#endif
        portage_reparer(DOSSIER "donnees");
        setenv("PS4_PAD_CTL", DOSSIER "manette.txt", 1);
        if (portage_demarrer(argc, argv)) { snprintf(raison, sizeof raison, "le fil du jeu n'a pas pu être créé"); fin = raison; }
    }
    uint64_t dernier_tick = 0, images_avant = 0, titre = 0;
    double t_avant = 0, t_note = 0, fps = 0;
    bool dit = false;
    uint64_t progres_vu = 0;
    double t_vue = 0;
    bool fige = false;
#ifdef RENDU_DIRECT
    bool etait_fige = false;
#endif
    int blocages = 0;
    while (appletMainLoop()) {
        mutexLock(&verrou_pad);
        padUpdate(&pad);
        const u64 b = padGetButtons(&pad);
        mutexUnlock(&verrou_pad);
        if (fin ? (b & HidNpadButton_Plus) != 0 : (b & HidNpadButton_Plus) && (b & HidNpadButton_Minus)) break;
        const double s = secondes();
        const uint64_t images = g_ps4_videoout_flip_count;
        if (s - t_avant >= 2) { fps = (double)(images - images_avant) / (s - t_avant); images_avant = images; t_avant = s; }
        if (armTicksToNs(armGetSystemTick() - dernier_tick) > 3000000000ull) { dernier_tick = armGetSystemTick(); nx_clock_tick(NULL, 0); }
        if (!fin && s - t_note >= 10) {
            t_note = s;
            const struct mallinfo tas = mallinfo();
            printf("[tas] %zu Mio pris, %zu Mio au plus, sur %llu\n", tas.uordblks >> 20, tas.arena >> 20, PORTAGE_TAS_HOTE >> 20);
            printf("[état] %.0f s, étape « %s », %lu images, %.1f par seconde, mémoire %u Mio (maximum %u) sur %u, %lu fautes, %lu Mio lus en %lu lectures, %lu octets de journal perdus\n",
                   s, portage_etape, images, fps, portage_memoire.places * 2, portage_memoire.maximum * 2, portage_memoire.reserve * 2, portage_memoire.fautes, portage_lus >> 20, (uint64_t)portage_lectures, perdus);
        }
#ifdef RENDU_DIRECT
        static RenduMesures m;
        static double t_mesure;
        static u64 avant;
        if (!console && !fin) {
            if (b & ~avant & HidNpadButton_Up && b & HidNpadButton_Minus) { etat_visible = !etat_visible; if (!etat_visible) bandeau(NULL, 0); t_mesure = 0; }
            if (s - t_mesure >= 1) {
                t_mesure = s;
                rendu_mesures(&m);
                char l[256];
                if (fige) { snprintf(l, sizeof l, "Plus rien n'avance depuis %d s. Laisser jusqu'à 3 minutes, l'état s'écrit dans le journal.", (int)(s - t_vue)); bandeau(l, 0xFF6060FF); }
                else if (etat_visible) {
                    snprintf(l, sizeof l, "TLOU essai 9   %d min %02d s   %.1f images/s   GPU %.0f ms   rendu %.0f ms   %u Mio   MOINS+HAUT : masquer   MOINS+PLUS : quitter", (int)s / 60, (int)s % 60, fps, m.gpu_ms, m.cpu_ms, portage_memoire.places * 2);
                    bandeau(l, 0xFFFFFFFF);
                } else if (etait_fige) bandeau(NULL, 0);
                etait_fige = fige;
            }
        }
        avant = b;
        if (t_note == s) printf("[rendu] GPU %.1f ms, processeur %.1f ms, %u dessins, %u shaders absents, %u pannes, Mio : anneau %u, textures %u, surfaces %u, code %u, divers %u, écran %u\n",
                                m.gpu_ms, m.cpu_ms, m.dessins, m.shaders_absents, rendu_test_pannes(), m.mio[0], m.mio[1], m.mio[2], m.mio[3], m.mio[4], m.mio[5]);
#endif
        // Le progrès : des images, ou, avant la première, des lectures de fichiers et des étapes.
        const uint64_t progres = images ? images | 1ull << 63 : (uint64_t)portage_lectures + (uint64_t)portage_etape;
        if (progres != progres_vu) {
            if (fige) printf("[blocage] le moteur est reparti après %.0f s\n", s - t_vue);
            progres_vu = progres; t_vue = s; fige = false;
        }
        if (!fin && s - t_vue > 20 && !fige) { fige = true; printf("[blocage] aucun progrès depuis 20 s, %lu images\n", images); if (blocages++ < 5) decrire_fils(); }
        if (!fin && fige && s - t_vue > 180) { snprintf(raison, sizeof raison, "le moteur est bloqué depuis 3 minutes, après %lu images", images); printf("[fin] %s\n", raison); fin = raison; }
        if (!titre && images > 1200) titre = (uint64_t)s;
        if (fin && !dit) {
            conclure(s, images, titre);
            vider();
            dit = true;
            afficher("\x1b[2J");
#ifdef RENDU_DIRECT
            if (!console && !ecran_fin()) ouvrir_console();
#endif
        }
        afficher("\x1b[3;1H");
        afficher("Temps     : %02d min %02d s\x1b[K\n", (int)s / 60, (int)s % 60);
        afficher("Étape     : %s\x1b[K\n", portage_etape);
        afficher("Images    : %lu, %.1f par seconde\x1b[K\n", images, fps);
        afficher("Mémoire   : %u Mio placés, %u au plus, sur %u\x1b[K\n", portage_memoire.places * 2, portage_memoire.maximum * 2, portage_memoire.reserve * 2);
        afficher("Fichiers  : %lu Mio lus\x1b[K\n", portage_lus >> 20);
        afficher("Processeur: %u MHz\x1b[K\n\n", nx_clock_get_mhz(0));
        afficher("Dernière ligne du journal :\n%.150s\x1b[K\n\x1b[K\n", derniere);
        if (fin) {
            afficher("\n\x1b[31mARRÊT\x1b[0m : %s\x1b[K\n\n%s\x1b[K\n\nLe journal est dans /switch/tlou/journal.txt.\nAppuyer sur PLUS pour quitter.\x1b[K\n", raison, conclusion);
        } else {
            if (fige) afficher("\n\x1b[31mPlus rien n'avance depuis %d s.\x1b[0m Laisser jusqu'à 3 minutes : l'état des fils s'écrit dans le journal.\x1b[K\n", (int)(s - t_vue));
            else if (titre) afficher("\n\x1b[32mLe moteur affiche des images depuis %lu min.\x1b[0m\x1b[K\n", ((uint64_t)s - titre) / 60);
            afficher("\nMOINS et PLUS ensemble pour quitter.\x1b[K\n");
        }
        if (console) consoleUpdate(NULL);
        svcSleepThread(100000000ll);
    }
    conclure(secondes(), (uint64_t)g_ps4_videoout_flip_count, titre);
    vider();
    // le tas a des pages placées ailleurs : rendre la main au menu homebrew planterait
    svcExitProcess();
}
