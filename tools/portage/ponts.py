#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Relie le code traduit aux services du moteur d'exécution.

Usage : ponts.py <ponts.txt> <guest_modules_synth.s> <sortie.c>
ponts.txt : « adresse shim_nom », les entrées de la PLT que PS4Recomp envoie à un service.
Le code traduit appelle s_0x<adresse> ; le moteur enregistre fn_0x<adresse> pour les modules synthétiques."""
import re, sys
from pathlib import Path
ponts = [(a, n, f's_{a}') for a, n in (l.split() for l in Path(sys.argv[1]).read_text().splitlines() if l)]
ponts += [('0x' + a, n, f'fn_0x{a}') for a, n in
          re.findall(r'^_fn_0x([0-9a-f]+):\n\s*adrp x0, _(\w+)@PAGE', Path(sys.argv[2]).read_text(), re.M)]
o = ['#include "x64ctx.h"', '''static inline __attribute__((always_inline)) void passer(X64Ctx *ctx, uint64_t rip, X64Func f) {
    uint64_t avant, apres; // une fibre reprise ici a pu changer FPCR
    __asm__ volatile("mrs %0, fpcr" : "=r"(avant));
    ctx->rip = rip;
    for (int i = 0; i < 8; i++) memcpy(&ctx->xmm[i], &ctx->vec[i], 16);
    f(ctx);
    ctx->rip = rip | 1ull << 62; // revenu : lu par portage_decrire_jeu
    for (int i = 0; i < 2; i++) memcpy(&ctx->vec[i], &ctx->xmm[i], 16);
    __asm__ volatile("mrs %0, fpcr" : "=r"(apres));
    if (__builtin_expect(apres != avant, 0)) __asm__ volatile("msr fpcr, %0" : : "r"(avant));
}''']
o += [f'void {n}(X64Ctx *);' for n in sorted({n for _, n, _ in ponts})]
o += [f'void {f}(X64Ctx *ctx) {{ passer(ctx, {a}ull, {n}); }}' for a, n, f in ponts]
Path(sys.argv[3]).write_text('\n'.join(o) + '\n')
print(len(ponts), 'ponts')
