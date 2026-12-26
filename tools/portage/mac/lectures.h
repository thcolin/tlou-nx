// SPDX-License-Identifier: GPL-2.0-or-later
// PORTAGE_LECTURES=<fichier> : note chaque lecture de fichier du moteur, « décalage taille chemin », pour paquet.py.
#pragma once
#include <stdio.h>
#include <sys/uio.h>
#include <unistd.h>
#ifdef __cplusplus
extern "C" {
#endif
ssize_t note_pread(int, void *, size_t, off_t);
ssize_t note_read(int, void *, size_t);
ssize_t note_readv(int, const struct iovec *, int);
ssize_t note_preadv(int, const struct iovec *, int, off_t);
size_t note_fread(void *, size_t, size_t, FILE *);
#ifdef __cplusplus
}
#endif
#define pread note_pread
#define read note_read
#define readv note_readv
#define preadv note_preadv
#define fread note_fread
