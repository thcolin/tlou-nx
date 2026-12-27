// SPDX-FileCopyrightText: Copyright 2024-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later
// Repris de 3rdparty/gcn-recompiler, dépôt Liawyer/TLOU-Remastered-Mac, commit 7ca6c3f, puis réduit.
// Lecture des tables de ressources du jeu : programmes SrtOp de gcn-recompiler (GPL-2.0-or-later), réduits aux
// opérations de ces scènes. Le même code tourne dans convertir, qui le compare à gcn-recompiler, et sur la Switch.
#pragma once
#include <stdint.h>
#include <string.h>
#include <vector>
#include "format.h"

enum { SRT_COPIE_SUITE = 100 }; // src, dst, n : n CopyImm qui se suivent

// Mots de l'opération, -1 si elle n'est pas gérée
static inline int srt_taille(const uint32_t* p) {
    switch (p[0]) {
    case 0: case 3: case 4: return 1;
    case 1: case 2: case 6: case 7: case 8: case 21: return 2;
    case 5: case 35: return 3;
    case 9: case 10: case 11: case 12: case 13: case 14: case 15: case 16: case 17: case 18: case 19: case 20: return 1;
    case 22: return 8;
    case SRT_COPIE_SUITE: return 4;
    default: return -1;
    }
}

// lire(adresse, octets) rend un pointeur vers les octets du jeu, ou nullptr ; note(mot, adresse, mots) dit d'où vient chaque valeur
template <class L, class N>
static inline bool srt_executer(const uint32_t* p, uint32_t n, const uint32_t* ud, uint32_t* plat, L&& lire, N&& note) {
    uint32_t pile[16], sp = 0, pc = 0;
    uint64_t ptrs[16], cur = 0;
    uint32_t np = 0;
    const auto mot = [&](uint64_t a) -> uint32_t { const uint32_t* q = lire(a, 4); return q ? *q : 0; };
    const auto ptr = [&](uint64_t a) -> uint64_t { const uint32_t* q = lire(a, 8); return q ? (q[0] | (uint64_t)q[1] << 32) & 0xFFFFFFFFFFFFull : 0; };
    while (pc < n) {
        const uint32_t* o = p + pc;
        switch (o[0]) {
        case 0: return true;
        case 1: ptrs[np++ & 15] = cur; cur = (ud[o[1]] | (uint64_t)ud[o[1] + 1] << 32) & 0xFFFFFFFFFFFFull; pc += 2; break;
        case 2: ptrs[np++ & 15] = cur; cur = ptr(cur + (uint64_t)o[1] * 4); pc += 2; break;
        case 3: ptrs[np++ & 15] = cur; cur = ptr(cur + (uint64_t)pile[--sp & 15] * 4); pc += 1; break;
        case 4: cur = ptrs[--np & 15]; pc += 1; break;
        case 5: note(o[2], cur + (uint64_t)o[1] * 4, 1u); plat[o[2]] = mot(cur + (uint64_t)o[1] * 4); pc += 3; break;
        case 6: { const uint64_t a = cur + (uint64_t)pile[--sp & 15] * 4; note(o[1], a, 1u); plat[o[1]] = mot(a); pc += 2; break; }
        case 7: pile[sp++ & 15] = plat[o[1]]; pc += 2; break;
        case 8: pile[sp++ & 15] = o[1]; pc += 2; break;
        case 17: pile[(sp - 1) & 15] = ~pile[(sp - 1) & 15]; pc += 1; break;
        case 20: { const uint32_t nb = pile[--sp & 15], de = pile[--sp & 15]; uint32_t& b = pile[(sp - 1) & 15]; b = (b >> (de & 31)) & (nb >= 32 ? ~0u : (1u << nb) - 1); pc += 1; break; }
        case 9: case 10: case 11: case 12: case 13: case 14: case 15: case 16: case 18: case 19: {
            const uint32_t b = pile[--sp & 15];
            uint32_t& a = pile[(sp - 1) & 15];
            switch (o[0]) {
            case 9: a += b; break; case 10: a -= b; break; case 11: a *= b; break; case 12: a <<= b & 31; break; case 13: a >>= b & 31; break;
            case 14: a &= b; break; case 15: a |= b; break; case 16: a ^= b; break; case 18: a = a < b ? a : b; break; default: a = a > b ? a : b;
            }
            pc += 1;
            break;
        }
        case 21: plat[o[1]] = (uint32_t)cur; plat[o[1] + 1] = (uint32_t)(cur >> 32) & 0xFFF; pc += 2; break;
        case 22: {
            const uint32_t* v = plat + o[1];
            const uint64_t base = v[0] | (uint64_t)(v[1] & 0xFFF) << 32;
            const uint32_t pas = v[1] >> 16 & 0x3FFF;
            const uint64_t taille = o[2] ? o[2] : pas ? (uint64_t)pas * v[2] : v[2];
            for (uint32_t i = 0; i < o[4]; i++) {
                const uint64_t d = (uint64_t)o[3] + 4 * i;
                if (base && d + 4 <= taille) note(o[5] + i, base + d, 1u);
                plat[o[5] + i] = base && d + 4 <= taille ? mot(base + d) : 0;
            }
            pc += 8;
            break;
        }
        case 35: if (!pile[--sp & 15]) memset(plat + o[1], 0, o[2] * 4); pc += 3; break;
        case SRT_COPIE_SUITE: {
            const uint64_t a = cur + (uint64_t)o[1] * 4;
            note(o[2], a, o[3]);
            const uint32_t* q = lire(a, o[3] * 4);
            if (q) for (uint32_t i = 0; i < o[3]; i++) plat[o[2] + i] = q[i]; // le plus souvent 4 ou 8 mots : l'appel à memcpy coûtait plus que la copie
            else for (uint32_t i = 0; i < o[3]; i++) plat[o[2] + i] = mot(a + 4 * i);
            pc += 4;
            break;
        }
        default: return false;
        }
    }
    return true;
}

template <class L>
static inline bool srt_executer(const uint32_t* p, uint32_t n, const uint32_t* ud, uint32_t* plat, L&& lire) { return srt_executer(p, n, ud, plat, lire, [](uint32_t, uint64_t, uint32_t) {}); }

static inline std::vector<uint32_t> srt_serrer(const std::vector<uint32_t>& p) {
    std::vector<uint32_t> r;
    for (size_t i = 0; i < p.size();) {
        const int t = srt_taille(&p[i]);
        if (t < 0) return p;
        if (p[i] == 5) {
            uint32_t n = 1;
            while (i + 3 * n + 2 < p.size() && p[i + 3 * n] == 5 && p[i + 3 * n + 1] == p[i + 1] + n && p[i + 3 * n + 2] == p[i + 2] + n) n++;
            if (n > 1) { const uint32_t o[4] = {SRT_COPIE_SUITE, p[i + 1], p[i + 2], n}; r.insert(r.end(), o, o + 4); i += 3 * n; continue; }
        }
        r.insert(r.end(), p.begin() + i, p.begin() + i + t);
        i += t;
    }
    return r;
}

// gcn_sharp_fetch -> mots du descripteur
static inline bool lecture(const Lecture* l, const uint32_t* plat, uint32_t* d) {
    if (l->sorte == 0) { memcpy(d, plat + l->ou[0], l->n * 4); return true; }
    if (l->sorte != 1) { memset(d, 0, l->n * 4); return false; }
    for (int i = 0; i < l->n; i++) d[i] = l->masque >> i & 1 ? plat[l->ou[i]] : l->imm[i];
    return true;
}
