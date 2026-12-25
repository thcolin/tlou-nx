// Accès mémoire du code traduit : adresse du jeu + base. Inclus par x64ctx.h (copie d'OlympusPort) à la place de X64_ADDR.
#ifndef BANC_MEMOIRE_H
#define BANC_MEMOIRE_H
#include <stdint.h>
#if defined(BANC_CAPTURE) // dans l'app Mac : chaque page touchée est copiée dans un miroir
uint64_t banc_toucher(uint64_t adresse);
#define X64_HOTE(a) banc_toucher((uint64_t)(a))
#elif defined(BANC_REGISTRE) // Switch : la base reste dans x28 (gcc -ffixed-x28)
register uint64_t x64_base __asm__("x28");
#define X64_HOTE(a) ((uint64_t)(a) + x64_base)
#else
extern uint64_t x64_base;
#define X64_HOTE(a) ((uint64_t)(a) + x64_base)
#endif
#ifdef BANC_TRACE // divergence.sh : la suite des accès, pour trouver le premier qui diffère entre deux versions
uint64_t banc_tracer(uint64_t adresse, uint32_t rva);
#define X64_ADDR(a, rva) banc_tracer((uint64_t)(a), (rva))
#else
#define X64_ADDR(a, rva) X64_HOTE(a)
#endif
#endif
