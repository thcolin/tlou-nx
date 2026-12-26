#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Fait le plus petit envoi possible : seulement les morceaux de fichiers que le jeu lit.

Usage : paquet.py <dossier du jeu> <sortie> <lectures.txt>...   (lectures.txt : PORTAGE_LECTURES, mac/lectures.c)
Le NRO recrée chaque fichier à sa taille réelle et n'y écrit que ces morceaux. Un fichier de moins de 1 Mio part entier.
Format, petit-boutiste : « TLOUPAQ1 », nombre de fichiers ; par fichier : longueur du chemin, chemin, taille, nombre de
morceaux, puis (début, taille) ; enfin les données, dans le même ordre."""
import os, struct, sys
from pathlib import Path
jeu, sortie = Path(sys.argv[1]).resolve(), Path(sys.argv[2])
GRAIN, MARGE = 1 << 18, 1  # 256 Kio, un grain de chaque côté
lus = {}
for f in sys.argv[3:]:
    for l in open(f):
        o, n, p = l.rstrip('\n').split(' ', 2)
        p = os.path.realpath(p)
        if p.startswith(str(jeu) + '/'):
            lus.setdefault(p[len(str(jeu)) + 1:], set()).update(range(int(o) // GRAIN - MARGE, (int(o) + int(n) - 1) // GRAIN + 1 + MARGE))
tete, morceaux, total = b'TLOUPAQ1' + struct.pack('<I', len(lus)), [], 0
for p in sorted(lus):
    taille = (jeu / p).stat().st_size
    blocs = range(-(-taille // GRAIN)) if taille < 1 << 20 else sorted(b for b in lus[p] if 0 <= b * GRAIN < taille)
    m = []
    for b in blocs:
        if m and m[-1][1] == b * GRAIN:
            m[-1][1] += GRAIN
        else:
            m.append([b * GRAIN, (b + 1) * GRAIN])
    m = [(a, min(z, taille) - a) for a, z in m]
    nom = p.encode()
    tete += struct.pack('<I', len(nom)) + nom + struct.pack('<QI', taille, len(m)) + b''.join(struct.pack('<QQ', *x) for x in m)
    morceaux.append((p, m))
    total += sum(n for _, n in m)
with open(sortie, 'wb') as s:
    s.write(tete)
    for p, m in morceaux:
        with open(jeu / p, 'rb') as f:
            for a, n in m:
                f.seek(a)
                s.write(f.read(n))
print(f'{len(lus)} fichiers, {total >> 20} Mio à envoyer, {sum((jeu / p).stat().st_size for p in lus) >> 20} Mio une fois posés')
