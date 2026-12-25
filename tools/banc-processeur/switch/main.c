// Le banc sur la Switch : rejoue les captures avec le code x64recomp et écrit resultats.csv sur la carte SD.
#include <switch.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>
#include "rejoue.h"
#include "gow3_settings.h"

#define DOSSIER "sdmc:/switch/tlou-banc/"
#define BLOC 0x200000ull

// clocks_nx.c vient d'OlympusPort : il demande 1785 / 768 / 1600 MHz, par clkrst ou par sys-clk quand il tourne.
FILE *g_gow3_log_file;
Gow3Settings g_settings = {.cpu_mhz = 1785, .gpu_mhz = 768, .mem_mhz = 1600, .clock_mode = GOW3_CLOCK_PROJECT};
void gow3_log_flush(void) { if (g_gow3_log_file) fflush(g_gow3_log_file); }
void nx_clock_tick(char *ligne, size_t taille);
unsigned nx_clock_get_mhz(int m);

// variantes.h : une ligne V(nom) par objet fait par variante.sh
#define V(nom) void lancer_##nom(X64Ctx *, uint64_t); void bornes_##nom(uint64_t *, uint64_t *);
#include "variantes.h"
#undef V
static const struct { const char *nom; Lanceur lance; void (*bornes)(uint64_t *, uint64_t *); } variantes[] = {
#define V(nom) {#nom, lancer_##nom, bornes_##nom},
#include "variantes.h"
};

static PadState pad;
static FILE *sortie;

uint64_t pf_ticks(void) { __asm__ volatile("isb"); return armGetSystemTick(); }
double pf_ns(uint64_t t) { return (double)t * 1e9 / (double)armGetSystemTickFreq(); }
void pf_froid(uint64_t a, uint64_t n) { armDCacheFlush((void *)a, n); }
void pf_froid_tout(void) {}
void pf_froid_code(uint64_t a, uint64_t n) { armDCacheFlush((void *)a, n); armICacheInvalidate((void *)a, n); }

int pf_continuer(void) {
    static uint64_t dernier;
    if (!appletMainLoop()) return 0;
    padUpdate(&pad);
    if (padGetButtonsDown(&pad) & HidNpadButton_Plus) return 0;
    if (armGetSystemTick() - dernier > 3 * armGetSystemTickFreq()) { // les réglages reviennent seuls : redemandés toutes les 3 s
        dernier = armGetSystemTick();
        nx_clock_tick(NULL, 0);
    }
    return 1;
}

// Fréquence réelle : 64 additions dépendantes prennent 64 cycles sur un Cortex-A57.
static double mesurer_mhz(void) {
    double mieux = 0;
    for (int k = 0; k < 5; k++) {
        uint64_t n = 200000, x = 1;
        const uint64_t t = pf_ticks();
        __asm__ volatile("1:\n.rept 64\nadd %0, %0, #1\n.endr\nsubs %1, %1, #1\nb.ne 1b\n" : "+r"(x), "+r"(n) : : "cc");
        const double mhz = 200000.0 * 64 / (pf_ns(pf_ticks() - t) / 1000.0);
        if (mhz > mieux) mieux = mhz;
    }
    return mieux;
}

void pf_note(const char *l) {
    printf("%s\n", l);
    consoleUpdate(NULL);
    if (!sortie) return;
    fprintf(sortie, "# %s ; CPU %u MHz demande au systeme, %.0f MHz mesures, memoire %u MHz\n", l, nx_clock_get_mhz(0), mesurer_mhz(), nx_clock_get_mhz(2));
    fflush(sortie);
}

static uint8_t *reserve;
static uint32_t nblocs;
static uint64_t places[4096];
static void liberer(void) { // sinon le menu homebrew retrouve un tas dont des pages manquent
    for (uint32_t i = 0; i < nblocs; i++) svcUnmapProcessCodeMemory(envGetOwnProcessHandle(), places[i], (uint64_t)reserve + i * BLOC, BLOC);
    nblocs = 0;
}

// Le tas de la Switch ne peut pas couvrir les adresses du jeu : des blocs de 2 Mio du tas sont placés aux bonnes
// adresses par svcMapProcessCodeMemory, comme lazy_mem.c d'OlympusPort.
uint64_t pf_memoire(const uint64_t *pages, uint32_t n) {
    char l[160];
    const Handle moi = envGetOwnProcessHandle();
    if (moi == INVALID_HANDLE || !n) { pf_note("pas de droit sur le processus : lancer le menu homebrew par-dessus un jeu"); return 0; }
    const uint64_t bas = pages[0] & ~(BLOC - 1), haut = (pages[n - 1] + CAPTURE_PAGE + BLOC - 1) & ~(BLOC - 1);
    uint32_t blocs = 0;
    for (uint32_t i = 0; i < n; i++) if (!i || pages[i] / BLOC != pages[i - 1] / BLOC) blocs++;
    virtmemLock();
    void *v = virtmemFindCodeMemory(haut - bas + 2 * BLOC, 0x10000);
    if (v && !virtmemAddReservation(v, haut - bas + 2 * BLOC)) v = NULL;
    virtmemUnlock();
    snprintf(l, sizeof l, "adresses 0x%lx a 0x%lx, %u blocs de 2 Mio, place %p", bas, haut, blocs, v);
    pf_note(l);
    if (!v) return 0;
    const uint64_t debut = ((uint64_t)v + BLOC - 1) & ~(BLOC - 1);
    reserve = blocs <= 4096 ? memalign(BLOC, blocs * BLOC) : NULL;
    if (!reserve) { pf_note("memoire insuffisante : lancer le menu homebrew par-dessus un jeu (R au lancement)"); return 0; }
    memset(reserve, 0, blocs * BLOC);
    for (uint32_t i = 0; i < n; i++) {
        if (i && pages[i] / BLOC == pages[i - 1] / BLOC) continue;
        const uint64_t dst = debut + (pages[i] & ~(BLOC - 1)) - bas, src = (uint64_t)reserve + nblocs * BLOC;
        Result rc = svcMapProcessCodeMemory(moi, dst, src, BLOC);
        if (R_SUCCEEDED(rc)) {
            places[nblocs++] = dst;
            rc = svcSetProcessMemoryPermission(moi, dst, BLOC, Perm_Rw);
        }
        if (R_FAILED(rc)) { snprintf(l, sizeof l, "placement refuse 0x%x a 0x%lx", rc, dst); pf_note(l); return 0; }
    }
    return debut - bas;
}

int main(void) {
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    appletSetAutoSleepDisabled(true);
    g_gow3_log_file = fopen(DOSSIER "journal.txt", "w");
    sortie = fopen(DOSSIER "resultats.csv", "w");
    printf("Banc processeur TLOU. + pour arreter.\n");
    if (!sortie) printf("Dossier " DOSSIER " absent.\n");
    else {
        fprintf(sortie, "version,capture,fonction,scene,differences,chaud_ns,froid_donnees_ns,froid_ns,lignes,jeu_ns,poids,empreinte\n");
        pf_continuer();
        svcSleepThread(1000000000ll);
        pf_note("debut");
        const uint64_t t = armGetSystemTick();
        rejoue_court = 1;
        if (!charger(DOSSIER "captures.bin"))
            for (size_t i = 0; i < sizeof variantes / sizeof *variantes && pf_continuer(); i++) {
                uint64_t a, b;
                variantes[i].bornes(&a, &b);
                rejouer(sortie, variantes[i].nom, variantes[i].lance, a, b - a);
            }
        char l[96];
        snprintf(l, sizeof l, "fin, %.0f s", pf_ns(armGetSystemTick() - t) / 1e9);
        pf_note(l);
        liberer();
        fclose(sortie);
        sortie = NULL;
    }
    if (g_gow3_log_file) { fclose(g_gow3_log_file); g_gow3_log_file = NULL; }
    printf("Termine. + pour quitter.\n");
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(NULL);
    }
    consoleExit(NULL);
    return 0;
}
