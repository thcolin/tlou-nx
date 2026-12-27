// SPDX-License-Identifier: GPL-2.0-or-later
// Inclus avant chaque source du moteur d'exécution compilée pour la Switch : ce que newlib n'a pas.
#pragma once
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct { int si_signo, si_code, si_errno, si_pid; void *si_addr; } portage_siginfo;
struct portage_sigaction {
    union { void (*sa_handler)(int); void (*sa_sigaction)(int, portage_siginfo *, void *); };
    sigset_t sa_mask;
    int sa_flags;
};
#define siginfo_t portage_siginfo
#define sigaction portage_sigaction
int portage_sigaction(int, const struct portage_sigaction *, struct portage_sigaction *);
#undef SA_SIGINFO
#undef SA_RESTART
#undef SA_ONSTACK
#undef SA_NODEFER
#undef SA_RESETHAND
#define SA_SIGINFO 2
#define SA_RESTART 0x10
#define SA_ONSTACK 0x20
#define SA_NODEFER 0x40
#define SA_RESETHAND 0x80

int pthread_cond_timedwait_relative_np(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);
int pthread_main_np(void);
int pthread_threadid_np(void *, uint64_t *);
int portage_nommer(const char *);
#define pthread_setname_np(nom) portage_nommer(nom)
int portage_nom(char *, size_t);
#define pthread_getname_np(fil, tampon, n) portage_nom(tampon, n)
#define PTHREAD_CANCEL_DISABLE_NP 0

#define CLOCK_UPTIME_RAW CLOCK_MONOTONIC
#ifndef CLOCK_THREAD_CPUTIME_ID
#define CLOCK_THREAD_CPUTIME_ID ((clockid_t)3)
#endif
#ifndef CLOCK_PROCESS_CPUTIME_ID
#define CLOCK_PROCESS_CPUTIME_ID ((clockid_t)2)
#endif
static inline uint64_t clock_gettime_nsec_np(clockid_t c) {
    struct timespec t;
    clock_gettime(c, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
// newlib n'a pas de fuseau dans struct tm : tm_isdst vaut toujours 0
#define tm_gmtoff tm_isdst
#define st_mtimespec st_mtim
#define st_atimespec st_atim
#define st_ctimespec st_ctim
#define st_birthtimespec st_ctim
#ifdef __cplusplus
}
#endif

// Appels qui passent la mémoire du jeu au noyau, ou qui créent un fil : versions de systeme.c.
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#ifdef __cplusplus
extern "C" {
#endif
int portage_open(const char *, int, ...);
ssize_t portage_read(int, void *, size_t);
ssize_t portage_write(int, const void *, size_t);
ssize_t pread(int, void *, size_t, off_t);
ssize_t pwrite(int, const void *, size_t, off_t);
int portage_cond_timedwait(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);
int portage_fil(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
size_t portage_fread(void *, size_t, size_t, FILE *);
int portage_close(int);
int portage_stat(const char *, struct stat *);
int portage_rename(const char *, const char *);
int portage_access(const char *, int);
int portage_ftruncate(int, off_t);
FILE *portage_fopen(const char *, const char *);
int portage_fclose(FILE *);
#ifdef __cplusplus
}
#endif
#define open portage_open
#define read portage_read
#define write portage_write
#define pthread_create portage_fil
#define pthread_cond_timedwait portage_cond_timedwait
#define fread portage_fread
#define close(f) portage_close(f)
#define stat(p, s) portage_stat(p, s)
#define rename(a, b) portage_rename(a, b)
#define ftruncate(f, n) portage_ftruncate(f, n)
#define fopen(p, m) portage_fopen(p, m)
#define fclose(f) portage_fclose(f)
#define access(p, m) portage_access(p, m)
