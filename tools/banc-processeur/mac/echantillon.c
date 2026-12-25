// Piles d'appel du code du jeu dans l'app Mac. `sample` ne voit que la fonction du haut : le code
// recompilé ne tient pas x29. Chaque fonction du jeu garde sur la pile hôte 16 octets, son adresse
// de retour et le RSP d'entrée (trampoline_arm64.s), contigus de sp jusqu'à x29.
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach-o/dyld.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern bool recomp_pc_in_guest_code(uint64_t pc);
extern void sonde_commande(const char *ligne);
#define MAXP 200

static bool lire(uint64_t a, void *p, size_t n) {
    mach_vm_size_t lu = 0;
    return mach_vm_read_overwrite(mach_task_self(), a, n, (mach_vm_address_t)p, &lu) == KERN_SUCCESS && lu == n;
}

static int pile(thread_t th, uint64_t *pcs) {
    arm_thread_state64_t s;
    mach_msg_type_number_t c = ARM_THREAD_STATE64_COUNT;
    if (thread_get_state(th, ARM_THREAD_STATE64, (thread_state_t)&s, &c) != KERN_SUCCESS) return 0;
    int n = 0;
    uint64_t pc = s.__pc, fp = s.__fp, sp = s.__sp;
    pcs[n++] = pc;
    bool jeu = recomp_pc_in_guest_code(pc);
    for (int tours = 0; tours < 64 && fp && n < MAXP; tours++) {
        if (jeu) {
            while (sp + 16 <= fp && n < MAXP) {
                uint64_t f[2];
                if (!lire(sp, f, 16)) return n;
                if (recomp_pc_in_guest_code(f[0])) pcs[n++] = f[0];
                sp += 16;
            }
        }
        uint64_t f[2];
        if (!lire(fp, f, 16)) return n;
        pcs[n++] = f[1];
        jeu = recomp_pc_in_guest_code(f[1]);
        sp = fp + 48; // cadre de _recomp_call_shim
        if (f[0] <= fp) break;
        fp = f[0];
    }
    return n;
}

static void echantillonner(const char *sortie, int secondes, int periode_us) {
    FILE *f = fopen(sortie, "wb");
    if (!f) return;
    thread_act_array_t l;
    mach_msg_type_number_t nl;
    task_threads(mach_task_self(), &l, &nl);
    thread_t th[16];
    int nt = 0;
    for (unsigned i = 0; i < nl && nt < 16; i++) {
        pthread_t p = pthread_from_mach_thread_np(l[i]);
        char nom[64] = "";
        if (p) pthread_getname_np(p, nom, sizeof nom);
        if (!strncmp(nom, "NdJobWorker", 11)) th[nt++] = l[i];
    }
    uint64_t base = (uint64_t)_dyld_get_image_header(0);
    const int tours = (int)((int64_t)secondes * 1000000 / periode_us);
    uint64_t t0 = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    for (int k = 0; k < tours; k++) {
        for (int i = 0; i < nt; i++) {
            uint64_t pcs[MAXP];
            if (thread_suspend(th[i]) != KERN_SUCCESS) continue;
            int n = pile(th[i], pcs);
            thread_resume(th[i]);
            uint32_t e[MAXP + 2] = {(uint32_t)i, (uint32_t)n};
            for (int j = 0; j < n; j++) {
                uint64_t d = pcs[j] - base;
                e[2 + j] = d < 0x40000000 ? (uint32_t)d : 0xffffffff;
            }
            fwrite(e, 4, (size_t)n + 2, f);
        }
        uint64_t but = t0 + (uint64_t)(k + 1) * periode_us * 1000, t = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        if (but > t) usleep((useconds_t)((but - t) / 1000));
    }
    fclose(f);
    fprintf(stderr, "[sonde] %d tours, %d threads, %.1f s\n", tours, nt, (clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - t0) / 1e9);
}

static void *ecoute(void *chemin) {
    long lu = 0;
    for (;;) {
        usleep(200000);
        FILE *f = fopen(chemin, "r");
        if (!f) continue;
        fseek(f, lu, SEEK_SET);
        char l[1024], s[900];
        int a, b;
        while (fgets(l, sizeof l, f)) {
            lu = ftell(f);
            if (sscanf(l, "ech %899s %d %d", s, &a, &b) == 3) echantillonner(s, a, b);
            else sonde_commande(l);
            fprintf(stderr, "[sonde] fini : %s", l);
        }
        fclose(f);
    }
    return NULL;
}

// Après un arrêt forcé, macOS demande à l'écran s'il faut rouvrir les fenêtres, et le jeu attend la réponse.
static void sans_question(void) {
    id cle = ((id (*)(Class, SEL, const char *))objc_msgSend)(objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), "ApplePersistenceIgnoreState");
    id oui = ((id (*)(Class, SEL, bool))objc_msgSend)(objc_getClass("NSNumber"), sel_registerName("numberWithBool:"), true);
    id dico = ((id (*)(Class, SEL, id, id))objc_msgSend)(objc_getClass("NSDictionary"), sel_registerName("dictionaryWithObject:forKey:"), oui, cle);
    id d = ((id (*)(Class, SEL))objc_msgSend)(objc_getClass("NSUserDefaults"), sel_registerName("standardUserDefaults"));
    ((void (*)(id, SEL, id))objc_msgSend)(d, sel_registerName("registerDefaults:"), dico);
}

__attribute__((constructor)) static void demarrer(void) {
    sans_question();
    const char *c = getenv("BANC_SONDE");
    pthread_t t;
    if (c) pthread_create(&t, NULL, ecoute, strdup(c));
}
