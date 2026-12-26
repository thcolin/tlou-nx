#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Rend au code traduit l'ordre des accès mémoire d'x86, que l'ARM ne garantit pas.

Usage : ordre.py <code traduit> <sortie> [adresses]
Chaque lecture entière hors de la pile devient une lecture « acquire », chaque écriture une écriture « release »
(x64_lire_T et x64_ecrire_T, commun/x64ctx.h). Avec un fichier d'adresses, seulement dans les fonctions qu'il nomme."""
import re, sys
from pathlib import Path
entree, sortie = Path(sys.argv[1]), Path(sys.argv[2])
seules = {l.split()[0] for l in Path(sys.argv[3]).read_text().splitlines() if l} if len(sys.argv) > 3 else None
DEBUT = re.compile(r'\*\((uint(?:8|16|32|64)_t)\*\)\((?=X64_ADDR\()')
FN = re.compile(r'^(?:static inline __attribute__\(\(always_inline\)\) )?\w+ \w+?_(0x[0-9a-f]+)\(X64Ctx \*ctx.*\{$')
n = {'lire': 0, 'ecrire': 0}


def fermer(l, i):
    p = 1
    while p:
        p += (l[i] == '(') - (l[i] == ')')
        i += 1
    return i


def ligne(l):
    o, i = '', 0
    while m := DEBUT.search(l, i):
        f = fermer(l, m.end())
        a = l[m.end():f - 1]
        if 'R_rsp' in a or 'R_rbp' in a:
            o += l[i:f]
        else:
            suite = re.match(r' = (?!=)', l[f:])
            if suite:
                d = f + suite.end()
                e, p = d, 0
                while l[e] != ';' or p:
                    p += (l[e] in '({') - (l[e] in ')}')
                    e += 1
                n['ecrire'] += 1
                o += l[i:m.start()] + f'x64_ecrire_{m[1]}({a}, {ligne(l[d:e])})'
                f = e
            else:
                n['lire'] += 1
                o += l[i:m.start()] + f'x64_lire_{m[1]}({a})'
        i = f
    return o + l[i:]


sortie.mkdir(parents=True, exist_ok=True)
for p in entree.iterdir():
    t = p.read_text()
    if p.name.startswith('game_') and p.suffix == '.c':
        L, dans = t.split('\n'), seules is None
        for k, l in enumerate(L):
            m = seules is not None and l.endswith('{') and FN.match(l)
            if m:
                dans = m[1] in seules
            if dans and 'X64_ADDR(' in l:
                L[k] = ligne(l)
        t = '\n'.join(L)
    q = sortie / p.name
    if not q.exists() or q.read_text() != t:
        q.write_text(t)
print(n)
