// SPDX-License-Identifier: GPL-2.0-or-later
// D'après le main.c que PS4Recomp génère, https://github.com/wie-project/PS4Recomp (GPL-2.0)
// Démarre le jeu : mémoire, modules, puis _start.
#include "recomp_runtime.h"
#include "ps4_sysmodule.h"
#include "ps4_vfs.h"
#include <pthread.h>
#include <stdlib.h>

void recomp_enter_guest(GuestContext *ctx, uint64_t fonction);
void portage_enregistrer(void);
int portage_rendu(GuestContext *ctx);
void ps4_signal_set_sigintr_addr(uint64_t a);
void f_0x6d1e10(GuestContext *);

const char *volatile portage_etape = "démarrage";
static GuestContext *volatile g_portage_ctx;
static int nombre;
static char **mots;

static void etape(const char *e) { portage_etape = e; fprintf(stderr, "[portage] %s\n", e); }

static void *jeu(void *x) {
    (void)x;
    etape("table des fonctions");
    portage_enregistrer();
    recomp_register_guest_modules();
    etape("mémoire du jeu");
    GuestContext *ctx = recomp_init_runtime_file("guest_image.bin", 0, "/app0/eboot.bin");
    if (!ctx || portage_rendu(ctx)) { fprintf(stderr, "[portage] mémoire du jeu impossible à préparer\n"); exit(1); }
    g_portage_ctx = ctx;
    etape("modules du jeu");
    static const RecompTlsModule tls[] = { // eboot, libSceFios2, libc, libSceFios2, libc
        {1, 0x1518060, 0, 0xb0, 8, 0xb0}, {2, 0x1c90020, 0, 0x40, 8, 0xf0}, {3, 0x1e9c020, 0x1a0, 0x490, 16, 0x580},
        {4, 0x1f20020, 0, 0x40, 8, 0x5c0}, {5, 0x212c020, 0x1a0, 0x490, 16, 0xa50}};
    recomp_init_tls_modules(ctx, tls, 5);
    recomp_init_process_param(ctx, 0x1518000);
    ps4_signal_set_sigintr_addr(0x1c23090);
    recomp_modules_start_preloaded(ctx);
    recomp_setup_entry_args(ctx, nombre, mots, 0x6d1e10);
    etape("jeu lancé");
    recomp_enter_guest(ctx, (uint64_t)f_0x6d1e10);
    fprintf(stderr, "[portage] le jeu est revenu de _start\n");
    exit(0);
}

int portage_demarrer(int argc, char **argv) {
    pthread_attr_t a;
    pthread_t fil;
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    nombre = argc; mots = argv;
    ps4_vfs_init(getenv("PS4_APP_DIR"), true);
    ps4_host_settings_init();
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 4 * 1024 * 1024);
    return pthread_create(&fil, &a, jeu, NULL);
}

#ifndef __SWITCH__
#include <sys/mman.h>
#include <unistd.h>
// PORTAGE_BLOCS=<fichier> : toutes les 5 s, les blocs de 2 Mio que le jeu a touchés, comme la Switch les placerait.
static void *relever(void *chemin) {
    enum { BLOC = 0x200000 };
    static const uint64_t plages[][2] = {{0, 0x40000000}, {0x7c0000000, 0x40000000}, {0x1000000000, 0xc0000000}, {0x1100000000, 0x80000000}, {0x1200000000, 0x40000000}};
    for (;;) {
        sleep(5);
        if (!g_portage_ctx) continue;
        FILE *f = fopen(chemin, "w");
        unsigned n = 0;
        for (size_t i = 0; f && i < sizeof plages / sizeof *plages; i++)
            for (uint64_t a = plages[i][0]; a < plages[i][0] + plages[i][1]; a += BLOC) {
                char v[BLOC / 4096];
                int vu = 0;
                if (mincore(g_portage_ctx->mem_base + a, BLOC, (void *)v)) continue;
                for (int k = 0; k < BLOC / getpagesize(); k++) vu |= v[k] & (MINCORE_INCORE | MINCORE_PAGED_OUT);
                if (vu) { fprintf(f, "%llx\n", (unsigned long long)(a / BLOC)); n++; }
            }
        if (f) fclose(f);
        fprintf(stderr, "[portage] %u blocs de 2 Mio touchés, %u Mio\n", n, n * 2);
    }
}
int main(int argc, char **argv) {
    pthread_t t;
    if (getenv("PORTAGE_BLOCS")) pthread_create(&t, NULL, relever, getenv("PORTAGE_BLOCS"));
    if (portage_demarrer(argc, argv)) return 1;
    ps4_host_run_main_loop();
}
#endif
