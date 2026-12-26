// SPDX-License-Identifier: GPL-2.0-or-later
// Ce que le moteur d'exécution attend d'un Unix et que newlib ou libnx ne donnent pas.
#include "portage_compat.h"
#undef read
#undef write
#undef fread
#undef pthread_create
#include "portage_compat.h"
#include "memoire.h"
#include "paquet.h"
#include <fcntl.h>
#include <stdarg.h>
#undef open
#include "rendu.h"
#include <switch.h>
#include <dirent.h>
#include <stdatomic.h>
#include <errno.h>
#include <ftw.h>
#include <limits.h>
#include <malloc.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/uio.h>
#include <unistd.h>
#include "ps4_quit.h"
#include "recomp_context.h"

// ---- fils : cœurs 0 à 2, à la priorité que le noyau partage par tranches de temps
#define PILE_DEFAUT (512u * 1024u)
typedef struct { void *(*f)(void *); void *x; } Depart;
static _Thread_local char nom_du_fil[32];
static _Atomic uint32_t suivant;
PortageFil portage_fils[96];

static void *partir(void *x) {
    const Depart d = *(Depart *)x;
    free(x);
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, (int)(suivant++ % 3), 7);
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3b);
    PortageFil *f = NULL;
    for (size_t i = 0; i < 96 && !f; i++) { Thread *libre = NULL; if (atomic_compare_exchange_strong(&portage_fils[i].fil, &libre, threadGetSelf())) f = &portage_fils[i]; }
    if (f) f->nom = nom_du_fil;
    void *r = d.f(d.x);
    if (f) { f->nom = NULL; f->fil = NULL; }
    return r;
}
int portage_fil(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) {
    pthread_attr_t la;
    Depart *d = malloc(sizeof *d);
    if (!d) return EAGAIN;
    *d = (Depart){f, x};
    if (!a) {
        pthread_attr_init(&la);
        pthread_attr_setstacksize(&la, PILE_DEFAUT);
        a = &la;
    }
    const int r = pthread_create(t, a, partir, d);
    if (r) { printf("[système] création de fil refusée : %d\n", r); free(d); }
    return r;
}
int portage_priorite(int p) { return R_SUCCEEDED(svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)p)) ? 0 : -1; }
int portage_nommer(const char *n) { snprintf(nom_du_fil, sizeof nom_du_fil, "%s", n); return 0; }
int portage_nom(char *n, size_t t) { snprintf(n, t, "%s", nom_du_fil); return 0; }
int pthread_main_np(void) { return 0; }
int pthread_threadid_np(void *t, uint64_t *id) { (void)t; return R_SUCCEEDED(svcGetThreadId(id, CUR_THREAD_HANDLE)) ? 0 : ESRCH; }
int pthread_cond_timedwait_relative_np(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *d) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += d->tv_sec + (t.tv_nsec + d->tv_nsec) / 1000000000;
    t.tv_nsec = (t.tv_nsec + d->tv_nsec) % 1000000000;
    return pthread_cond_timedwait(c, m, &t);
}
int pthread_kill(pthread_t t, int s) { (void)t; (void)s; return 0; }
int pthread_sigmask(int h, const sigset_t *s, sigset_t *o) { (void)h; (void)s; if (o) sigemptyset(o); return 0; }
int portage_sigaction(int s, const struct portage_sigaction *n, struct portage_sigaction *o) {
    (void)s; (void)n;
    if (o) memset(o, 0, sizeof *o);
    return 0;
}

// ---- fichiers : le noyau ne provoque pas le placement de la mémoire du jeu, les plages sont placées avant
static pthread_mutex_t verrous[16] = {[0 ... 15] = PTHREAD_MUTEX_INITIALIZER};
static void ecrit(const void *p, size_t n) {
    const uint64_t a = (uint64_t)p - (uint64_t)portage_base;
    if (n && portage_base && a < PORTAGE_ESPACE) rendu_memoire_ecrite(a, n);
}
ssize_t portage_read(int fd, void *p, size_t n) { portage_toucher(p, n); const ssize_t r = read(fd, p, n); if (r > 0) ecrit(p, (size_t)r); return r; }
int portage_open(const char *c, int o, ...) {
    va_list a;
    va_start(a, o);
    const int fd = open(c, o, o & O_CREAT ? va_arg(a, int) : 0);
    va_end(a);
    paquet_ouvert(fd, c);
    return fd;
}
ssize_t portage_write(int fd, const void *p, size_t n) { portage_toucher(p, n); return write(fd, p, n); }
size_t portage_fread(void *p, size_t t, size_t n, FILE *f) { portage_toucher(p, t * n); const size_t r = fread(p, t, n, f); ecrit(p, r * t); return r; }
_Atomic uint64_t portage_lus, portage_lectures;
ssize_t pread(int fd, void *p, size_t n, off_t o) {
    pthread_mutex_t *v = &verrous[(unsigned)fd & 15];
    portage_toucher(p, n);
    paquet_controler(fd, (uint64_t)o, n);
    pthread_mutex_lock(v);
    const off_t avant = lseek(fd, 0, SEEK_CUR);
    size_t fait = 0;
    ssize_t r = -1;
    if (avant >= 0 && lseek(fd, o, SEEK_SET) >= 0) {
        while (fait < n && (r = read(fd, (char *)p + fait, n - fait)) > 0) fait += (size_t)r;
        lseek(fd, avant, SEEK_SET);
    }
    pthread_mutex_unlock(v);
    ecrit(p, fait);
    portage_lus += fait;
    portage_lectures++;
    return fait || r >= 0 ? (ssize_t)fait : -1;
}
ssize_t pwrite(int fd, const void *p, size_t n, off_t o) {
    pthread_mutex_t *v = &verrous[(unsigned)fd & 15];
    portage_toucher(p, n);
    pthread_mutex_lock(v);
    const off_t avant = lseek(fd, 0, SEEK_CUR);
    ssize_t r = avant >= 0 && lseek(fd, o, SEEK_SET) >= 0 ? write(fd, p, n) : -1;
    lseek(fd, avant, SEEK_SET);
    pthread_mutex_unlock(v);
    return r;
}
#define VECTEUR(nom, appel) { ssize_t t = 0; for (int i = 0; i < k; i++) { const ssize_t r = appel; if (r < 0) return t ? t : r; t += r; if ((size_t)r < v[i].iov_len) break; } return t; }
ssize_t readv(int fd, const struct iovec *v, int k) VECTEUR(readv, portage_read(fd, v[i].iov_base, v[i].iov_len))
ssize_t writev(int fd, const struct iovec *v, int k) VECTEUR(writev, portage_write(fd, v[i].iov_base, v[i].iov_len))
ssize_t preadv(int fd, const struct iovec *v, int k, off_t o) VECTEUR(preadv, pread(fd, v[i].iov_base, v[i].iov_len, o + t))
ssize_t pwritev(int fd, const struct iovec *v, int k, off_t o) VECTEUR(pwritev, pwrite(fd, v[i].iov_base, v[i].iov_len, o + t))

int nftw(const char *d, int (*f)(const char *, const struct stat *, int, struct FTW *), int n, int options) {
    char c[PATH_MAX];
    struct stat s;
    struct FTW w = {0, 0};
    DIR *r = opendir(d);
    if (!r) return -1;
    for (struct dirent *e; (e = readdir(r));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(c, sizeof c, "%s/%s", d, e->d_name);
        if (stat(c, &s)) continue;
        const int x = S_ISDIR(s.st_mode) ? nftw(c, f, n, options) : f(c, &s, FTW_F, &w);
        if (x) { closedir(r); return x; }
    }
    closedir(r);
    return stat(d, &s) ? -1 : f(d, &s, options & FTW_DEPTH ? FTW_DP : FTW_D, &w);
}
static int effacer(const char *p, const struct stat *s, int t, struct FTW *w) { (void)s; (void)w; return t == FTW_DP || t == FTW_D ? rmdir(p) : unlink(p); }
int removefile(const char *p, void *e, int o) { (void)e; (void)o; return nftw(p, effacer, 16, FTW_DEPTH); }
char *realpath(const char *p, char *r) {
    struct stat s;
    if (stat(p, &s)) return NULL;
    if (!r && !(r = malloc(PATH_MAX))) return NULL;
    if (r != p) snprintf(r, PATH_MAX, "%s", p);
    const size_t n = strlen(r);
    if (n && r[n - 1] == '/' && !(n > 1 && r[n - 2] == ':')) r[n - 1] = 0;
    return r;
}

// ---- divers
int kqueue(void) { static _Atomic int n = 0x4000; return n++; } // seulement un numéro que rien d'autre ne porte
int getrlimit(int q, struct rlimit *r) { r->rlim_max = RLIM_INFINITY; r->rlim_cur = q == RLIMIT_NOFILE ? 256 : RLIM_INFINITY; return 0; }
int getrusage(int q, struct rusage *r) {
    u64 t = 0;
    memset(r, 0, sizeof *r);
    if (q == RUSAGE_THREAD) svcGetInfo(&t, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX);
    else t = armGetSystemTick();
    const uint64_t us = armTicksToNs(t) / 1000;
    r->ru_utime = (struct timeval){(time_t)(us / 1000000), (suseconds_t)(us % 1000000)};
    r->ru_maxrss = (long)portage_memoire.maximum * 2048;
    return 0;
}
int getpagesize(void) { return 4096; }
int pause(void) { for (;;) svcSleepThread(1000000000ll); }
struct passwd *getpwuid(uid_t u) { (void)u; return NULL; }
uid_t getuid(void) { return 1000; }

double ps4_quit_newest_file_age(const char *d) { (void)d; return 1e9; }
double ps4_quit_wait_for_saves(const ps4_quit_saves *s) { (void)s; return 0; }
void ps4_quit_on_term(void (*q)(int)) { (void)q; }
void ps4_log_drain_sync(double s) { (void)s; fflush(NULL); }

// ---- son : 48 kHz stéréo par audout, qui donne le rythme
bool portage_son(const float *s, uint32_t trames) {
    enum { TAMPONS = 6, TRAMES = 1024 };
    static int16_t memoire[TAMPONS][TRAMES * 2] __attribute__((aligned(0x1000)));
    static AudioOutBuffer t[TAMPONS];
    static int etat, courant, pris;
    static uint32_t rempli;
    if (etat < 0) return false;
    if (!etat) {
        const Result rc = audoutInitialize();
        if (R_FAILED(rc) || R_FAILED(audoutStartAudioOut())) { printf("[son] audout refusé 0x%x : le jeu continue sans son\n", rc); etat = -1; return false; }
        const bool trois = R_SUCCEEDED(svcSetThreadCoreMask(CUR_THREAD_HANDLE, 3, 8));
        svcSetThreadPriority(CUR_THREAD_HANDLE, 0x2c);
        printf("[son] sortie ouverte, 48 kHz, cœur %s\n", trois ? "3" : "0 à 2");
        etat = 1;
    }
    for (uint32_t i = 0; i < trames * 2; i++) memoire[courant][rempli++] = (int16_t)(s[i] * 32767.0f);
    if (rempli < TRAMES * 2) return true;
    armDCacheFlush(memoire[courant], sizeof memoire[0]);
    t[courant] = (AudioOutBuffer){NULL, memoire[courant], sizeof memoire[0], sizeof memoire[0], 0};
    audoutAppendAudioOutBuffer(&t[courant]);
    rempli = 0;
    courant = (courant + 1) % TAMPONS;
    for (pris++; pris >= TAMPONS - 1;) {
        AudioOutBuffer *fini;
        u32 n = 0;
        if (R_FAILED(audoutWaitPlayFinish(&fini, &n, 1000000000ull))) break;
        pris -= (int)n;
    }
    return true;
}

long sysconf(int n) {
    switch (n) {
    case _SC_PAGESIZE: return 4096;
    case _SC_NPROCESSORS_ONLN: case _SC_NPROCESSORS_CONF: return 3;
    case _SC_OPEN_MAX: return 256;
    default: errno = EINVAL; return -1;
    }
}
int posix_memalign(void **p, size_t a, size_t n) { return (*p = memalign(a, n)) ? 0 : ENOMEM; }
int futimes(int f, const struct timeval t[2]) { (void)f; (void)t; return 0; } // FAT : dates non modifiables ici
DIR *fdopendir(int f) { (void)f; errno = ENOTSUP; return NULL; }
int _getentropy_r(struct _reent *r, void *p, size_t n) { (void)r; randomGet(p, n); return 0; }
