// SPDX-License-Identifier: GPL-2.0-or-later
// D'après lazy_mem.c d'OlympusPort, https://github.com/KaueSantosOFC/OlympusPort
#include "memoire.h"
#include "rendu.h"
#include <switch.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <errno.h>

volatile uint8_t portage_blocs[PORTAGE_ESPACE / PORTAGE_BLOC];
volatile PortageMemoire portage_memoire;
uint8_t *portage_base;
bool portage_emulateur;
void portage_alloue(uint64_t a, uint64_t n) { if (portage_emulateur && a < 0x1000000000) portage_placer(a, n); }
static uint16_t source[PORTAGE_ESPACE / PORTAGE_BLOC]; // numéro du bloc de la réserve
static uint16_t libres[4096];
static uint8_t *reserve;
static size_t taille_reserve;
static Mutex verrou;

// Remplace celui de libnx : le début du tas va à malloc, le reste, aligné sur 2 Mio, à la mémoire du jeu.
void __libnx_initheap(void) {
    extern char *fake_heap_start, *fake_heap_end;
    void *a;
    size_t n;
    if (envHasHeapOverride()) { a = envGetHeapOverrideAddr(); n = envGetHeapOverrideSize(); }
    else {
        u64 total = 0, pris = 0;
        svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
        svcGetInfo(&pris, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
        n = total > pris + PORTAGE_BLOC ? (total - pris - PORTAGE_BLOC) & ~(PORTAGE_BLOC - 1) : 0x10000000;
        while (R_FAILED(svcSetHeapSize(&a, n)) && n > PORTAGE_BLOC) n -= 8 * PORTAGE_BLOC;
    }
    const uint64_t fin = (uint64_t)a + n;
    uint64_t coupe = ((uint64_t)a + PORTAGE_TAS_HOTE + PORTAGE_BLOC - 1) & ~(PORTAGE_BLOC - 1);
    if (coupe > fin) coupe = fin;
    fake_heap_start = a;
    fake_heap_end = (char *)coupe;
    reserve = (uint8_t *)coupe;
    taille_reserve = fin - coupe;
}

// Les seules adresses que le jeu occupe : elles seules doivent être libres (docs/banc-processeur.md).
static const struct { uint64_t debut, taille; } plages[] = {
    {0, 0x40000000}, {0x7c0000000, 0x40000000}, {0x1000000000, 0xc0000000}, {0x1100000000, 0x80000000}, {0x1200000000, 0x40000000}};
#define NPLAGES (sizeof plages / sizeof *plages)

static bool chevauche(uint64_t a, uint64_t n, uint64_t b, uint64_t m) { return a < b + m && b < a + n; }
static bool libre(uint64_t a, uint64_t n) {
    while (n) {
        MemoryInfo i;
        u32 p;
        if (R_FAILED(svcQueryMemory(&i, &p, a)) || (i.type & 0xff) != MemType_Unmapped) return false;
        const uint64_t f = i.addr + i.size - a;
        if (f >= n) return true;
        a += f; n -= f;
    }
    return true;
}

// La poignée du processus : donnée par le menu homebrew sur la console. Ryujinx n'en donne pas ; comme hbloader, le
// programme se l'envoie alors à lui-même, par un message dont le noyau traduit la poignée.
static Handle moi = INVALID_HANDLE, serveur;
static void recevoir(void *x) {
    (void)x;
    s32 i;
    void *tls = armGetTls();
    hipcMakeRequestInline(tls);
    if (R_FAILED(svcReplyAndReceive(&i, &serveur, 1, INVALID_HANDLE, UINT64_MAX))) return;
    const HipcParsedRequest r = hipcParseRequest(tls);
    if (r.meta.num_copy_handles == 1) moi = r.data.copy_handles[0];
    svcCloseHandle(serveur);
}
static void prendre_poignee(void) {
    static Thread t;
    Handle client;
    moi = envGetOwnProcessHandle();
    if (moi != INVALID_HANDLE || !portage_emulateur) return;
    if (R_FAILED(svcCreateSession(&serveur, &client, 0, 0)) || R_FAILED(threadCreate(&t, recevoir, NULL, NULL, 0x4000, 0x20, 0))) return;
    threadStart(&t);
    hipcMakeRequestInline(armGetTls(), .num_copy_handles = 1).copy_handles[0] = CUR_PROCESS_HANDLE;
    svcSendSyncRequest(client);
    svcCloseHandle(client);
    threadWaitForExit(&t);
    threadClose(&t);
}

// 621 blocs touchés en 25 minutes au titre : moins que cela ne sert à rien d'essayer.
#define BLOCS_UTILES 700
#define LANCER "Lance un jeu en maintenant R, l'icône hbmenu ne convient pas."
const char *portage_refus;
uint8_t *portage_espace(void) {
    if (portage_base) return portage_base;
    prendre_poignee();
    u64 r = 0, tr = 0, t = 0, tt = 0, al = 0, tal = 0, tot = 0, use = 0;
    svcGetInfo(&r, InfoType_AslrRegionAddress, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&tr, InfoType_AslrRegionSize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&t, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&tt, InfoType_HeapRegionSize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&al, InfoType_AliasRegionAddress, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&tal, InfoType_AliasRegionSize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&tot, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&use, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    printf("[mémoire] adresses 0x%lx + 0x%lx, tas 0x%lx + 0x%lx, alias 0x%lx + 0x%lx, mémoire %lu Mio dont %lu prises\n", r, tr, t, tt, al, tal, tot >> 20, use >> 20);
    if (moi == INVALID_HANDLE) { printf("[mémoire] pas de droit sur le processus\n"); portage_refus = LANCER; return NULL; }
    // le moteur distingue une adresse de l'hôte d'une adresse du jeu par sa valeur : la base passe au-dessus
    uint64_t base = 0;
    uint64_t d = r > PORTAGE_ESPACE ? r : PORTAGE_ESPACE;
    for (d = (d + PORTAGE_BLOC - 1) & ~(PORTAGE_BLOC - 1); !base && d + PORTAGE_ESPACE <= r + tr; d += 32 * PORTAGE_BLOC) {
        size_t i = 0;
        for (; i < NPLAGES; i++) {
            const uint64_t a = d + plages[i].debut, n = plages[i].taille;
            if (chevauche(a, n, t, tt) || chevauche(a, n, al, tal) || !libre(a, n)) break;
        }
        if (i == NPLAGES) base = d;
    }
    if (!base) {
        printf("[mémoire] aucune place pour les adresses du jeu, espace de %lu Gio\n", tr >> 30);
        portage_refus = tr < 0x4000000000ull ? LANCER : "Les adresses du jeu sont prises : relance le programme.";
        return NULL;
    }
    const uint32_t n = (uint32_t)(taille_reserve / PORTAGE_BLOC < 4095 ? taille_reserve / PORTAGE_BLOC : 4095);
    if (n < BLOCS_UTILES) { printf("[mémoire] seulement %lu Mio pour le jeu, il en faut %u\n", taille_reserve >> 20, BLOCS_UTILES * 2); portage_refus = LANCER; return NULL; }
    virtmemLock();
    for (size_t i = 0; i < NPLAGES; i++) virtmemAddReservation((void *)(base + plages[i].debut), plages[i].taille);
    virtmemUnlock();
    for (uint32_t i = 0; i < n; i++) libres[i] = (uint16_t)i;
    portage_memoire.reserve = n;
    portage_base = (uint8_t *)base;
    printf("[mémoire] base 0x%lx, réserve de %u blocs de 2 Mio (%u Mio)\n", base, n, n * 2);
    if (portage_emulateur) { portage_placer(0, 0x4000000); portage_placer(0x7ff000000, 0x1000000); 
        // les grands tas du jeu ne tiendraient pas en entier : les blocs relevés sur le Mac (PORTAGE_BLOCS), élargis
        FILE *f = fopen("emulateur.txt", "r");
        for (unsigned long b; f && fscanf(f, "%lx", &b) == 1;) if (b < PORTAGE_ESPACE / PORTAGE_BLOC) portage_placer(b * PORTAGE_BLOC, PORTAGE_BLOC);
        if (f) fclose(f);
    } // image, TLS, pile principale
    return portage_base;
}

static bool placer_bloc(uint64_t b) {
    bool ok = true;
    mutexLock(&verrou);
    if (!portage_blocs[b]) {
        const uint32_t reste = portage_memoire.reserve - portage_memoire.places;
        Result rc = 1;
        if (reste) {
            const uint16_t s = libres[reste - 1];
            const uint64_t src = (uint64_t)reserve + s * PORTAGE_BLOC, dst = (uint64_t)portage_base + b * PORTAGE_BLOC;
            if (!portage_emulateur) memset((void *)src, 0, PORTAGE_BLOC); // là-bas la réserve est neuve, et la toucher coûterait la mémoire du Mac
            rc = svcMapProcessCodeMemory(moi, dst, src, PORTAGE_BLOC);
            if (R_SUCCEEDED(rc) && R_FAILED(rc = svcSetProcessMemoryPermission(moi, dst, PORTAGE_BLOC, Perm_Rw)))
                svcUnmapProcessCodeMemory(moi, dst, src, PORTAGE_BLOC);
            if (R_SUCCEEDED(rc)) {
                source[b] = s;
                portage_memoire.places++;
                if (portage_memoire.places > portage_memoire.maximum) portage_memoire.maximum = portage_memoire.places;
                portage_blocs[b] = 1;
            }
        }
        if (R_FAILED(rc)) {
            portage_memoire.erreur = rc;
            portage_memoire.adresse = b * PORTAGE_BLOC;
            portage_memoire.refus++;
            ok = false;
        }
    }
    mutexUnlock(&verrou);
    return ok;
}

bool portage_placer(uint64_t a, uint64_t n) {
    if (!n || a >= PORTAGE_ESPACE || n > PORTAGE_ESPACE - a) return false;
    bool ok = true;
    for (uint64_t b = a / PORTAGE_BLOC; b <= (a + n - 1) / PORTAGE_BLOC; b++) if (!portage_blocs[b]) ok &= placer_bloc(b);
    return ok;
}
void portage_toucher(const void *p, size_t n) {
    const uint64_t a = (uint64_t)p - (uint64_t)portage_base;
    if (portage_base && a < PORTAGE_ESPACE) portage_placer(a, n);
}
void portage_retirer(uint64_t a, uint64_t n) {
    if (a >= PORTAGE_ESPACE || n > PORTAGE_ESPACE - a) return;
    const uint64_t fin = a + n;
    for (uint64_t x = a; x < fin;) {
        const uint64_t b = x / PORTAGE_BLOC, suite = (b + 1) * PORTAGE_BLOC, bout = suite < fin ? suite : fin;
        if (portage_blocs[b]) {
            if (bout - x < PORTAGE_BLOC || portage_emulateur) memset(portage_base + x, 0, bout - x);
            else {
                rendu_memoire_retiree(x, PORTAGE_BLOC);
                mutexLock(&verrou);
                const uint64_t src = (uint64_t)reserve + source[b] * PORTAGE_BLOC, dst = (uint64_t)portage_base + b * PORTAGE_BLOC;
                if (portage_blocs[b] && R_SUCCEEDED(svcUnmapProcessCodeMemory(moi, dst, src, PORTAGE_BLOC))) {
                    portage_blocs[b] = 0;
                    libres[portage_memoire.reserve - portage_memoire.places] = source[b];
                    portage_memoire.places--;
                    mutexUnlock(&verrou);
                } else {
                    mutexUnlock(&verrou);
                    memset(portage_base + x, 0, PORTAGE_BLOC);
                }
            }
        }
        x = bout;
    }
}

// Appelé par entree.s avec ce que le noyau donne : x0 à x8, lr, sp, pc, pstate, afsr0, afsr1, esr, far.
typedef struct { uint64_t x[9], lr, sp, pc; uint32_t pstate, afsr0, afsr1, esr; uint64_t far; } Exception;
int portage_faute(uint32_t type, const Exception *e) {
    (void)type;
    const uint32_t ec = e ? e->esr >> 26 : 0;
    if (!portage_base || (ec != 0x24 && ec != 0x25)) return 0;
    const uint64_t a = e->far - (uint64_t)portage_base;
    if (a >= PORTAGE_ESPACE) return 0;
    const bool deja = portage_blocs[a / PORTAGE_BLOC]; // un autre fil vient de le placer, ou l'accès est interdit
    static uint64_t dernier;
    static uint32_t repete;
    if (deja) {
        if (dernier == e->far && ++repete > 1000) return 0;
        if (dernier != e->far) { dernier = e->far; repete = 0; }
        return 1;
    }
    portage_memoire.fautes++;
    return placer_bloc(a / PORTAGE_BLOC);
}

// ---- mmap et compagnie, tels que le moteur de PS4Recomp s'en sert
static bool au_jeu(const void *p) { return portage_base && (uint64_t)p - (uint64_t)portage_base < PORTAGE_ESPACE; }
void *mmap(void *p, size_t n, int prot, int drapeaux, int fd, off_t o) {
    (void)prot; (void)o;
    if (drapeaux & MAP_FIXED) {
        if (!au_jeu(p) || fd >= 0) { errno = EINVAL; return MAP_FAILED; }
        portage_retirer((uint64_t)p - (uint64_t)portage_base, n);
        return p;
    }
    if (fd >= 0) { errno = ENODEV; return MAP_FAILED; }
    void *q = memalign(0x1000, (n + 0xfff) & ~(size_t)0xfff);
    if (!q) { errno = ENOMEM; return MAP_FAILED; }
    memset(q, 0, n);
    return q;
}
int munmap(void *p, size_t n) {
    if (au_jeu(p)) portage_retirer((uint64_t)p - (uint64_t)portage_base, n);
    else { svcSetMemoryPermission(p, (n + 0xfff) & ~(size_t)0xfff, Perm_Rw); free(p); }
    return 0;
}
int mprotect(void *p, size_t n, int prot) {
    if (au_jeu(p)) return 0;
    return R_SUCCEEDED(svcSetMemoryPermission(p, n, prot & PROT_WRITE ? Perm_Rw : prot & PROT_READ ? Perm_R : Perm_None)) ? 0 : -1;
}
int madvise(void *p, size_t n, int conseil) {
    if (au_jeu(p) && (conseil == MADV_DONTNEED || conseil == MADV_FREE)) portage_retirer((uint64_t)p - (uint64_t)portage_base, n);
    return 0;
}
int msync(void *p, size_t n, int f) { (void)p; (void)n; (void)f; return 0; }
int mlock(const void *p, size_t n) { (void)p; (void)n; return 0; }
int munlock(const void *p, size_t n) { (void)p; (void)n; return 0; }
