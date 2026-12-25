// Un fichier de captures : des enregistrements à la suite, chacun suivi de ses pages.
#ifndef CAPTURE_H
#define CAPTURE_H
#include <stdint.h>
#define CAPTURE_MAGIE 0x31434e4142554c54ull // TLUBANC1
#define CAPTURE_PAGE 4096
typedef struct {
    uint64_t magie;
    uint64_t fonction;
    uint32_t scene;      // 0 université, 1 Boston
    uint32_t pages;      // touchées
    uint32_t ecrites;    // dont modifiées
    uint32_t lignes;     // lignes de 64 octets touchées
    uint64_t gpr[16], fs_base;
    uint8_t vec[16][32];
    uint64_t gpr_apres[16];
    uint8_t vec_apres[2][16]; // xmm0, xmm1
    uint32_t jeu_identique;   // le jeu a rendu la même mémoire et le même rax
    float poids;              // nombre d'appels que cette capture représente, à un facteur près par fonction
    uint64_t jeu_ns;          // durée du même appel dans le jeu
} Capture;
// puis : uint64_t adresses[pages] (bit 0 : modifiée), pages avant[pages], pages après[ecrites]
#endif
