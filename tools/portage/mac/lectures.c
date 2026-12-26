// SPDX-License-Identifier: GPL-2.0-or-later
#include "lectures.h"
#undef pread
#undef read
#undef readv
#undef preadv
#undef fread
#include <fcntl.h>
#include <stdlib.h>
#include <sys/param.h>
static void noter(int fd, off_t o, ssize_t n) {
    static FILE *f;
    static int vu;
    char p[MAXPATHLEN];
    if (!vu) { vu = 1; if (getenv("PORTAGE_LECTURES")) f = fopen(getenv("PORTAGE_LECTURES"), "a"); }
    if (!f || n <= 0 || fcntl(fd, F_GETPATH, p) < 0) return;
    fprintf(f, "%lld %zd %s\n", (long long)o, n, p);
    fflush(f);
}
ssize_t note_pread(int d, void *p, size_t n, off_t o) { const ssize_t r = pread(d, p, n, o); noter(d, o, r); return r; }
ssize_t note_read(int d, void *p, size_t n) { const off_t o = lseek(d, 0, SEEK_CUR); const ssize_t r = read(d, p, n); if (o >= 0) noter(d, o, r); return r; }
ssize_t note_readv(int d, const struct iovec *v, int k) { const off_t o = lseek(d, 0, SEEK_CUR); const ssize_t r = readv(d, v, k); if (o >= 0) noter(d, o, r); return r; }
ssize_t note_preadv(int d, const struct iovec *v, int k, off_t o) { const ssize_t r = preadv(d, v, k, o); noter(d, o, r); return r; }
size_t note_fread(void *p, size_t t, size_t n, FILE *f) { const off_t o = ftello(f); const size_t r = fread(p, t, n, f); if (o >= 0) noter(fileno(f), o, (ssize_t)(r * t)); return r; }
