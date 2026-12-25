#!/usr/bin/env python3
"""Lit les piles relevées par mac/echantillon.c.

Usage : piles.py <exécutable> <piles.bin>[,<piles.bin>...] [--couvrir <fichier d'adresses>] [--json <sortie>]
"""
import argparse, bisect, collections, json, struct, subprocess

ATTENTE = ('usleep', 'nanosleep', 'cond', 'Sema', 'sema', 'EventFlag', 'equeue', 'Equeue', 'spin_pause_sleep', 'mutex_lock_slow', 'WaitEqueue')


def symboles(exe):
    l = []
    for s in subprocess.run(['nm', '-n', exe], capture_output=True, text=True).stdout.split('\n'):
        p = s.split()
        if len(p) == 3 and p[1] in 'tTsS' and not p[2].startswith(('L_', 'l_', 'ltmp')):
            l.append((int(p[0], 16) - 0x100000000, p[2][1:]))
    return [a for a, _ in l], [n for _, n in l]


def lire(chemin, adr, noms):
    d = open(chemin, 'rb').read()
    o, cache = 0, {}
    while o + 8 <= len(d):
        th, n = struct.unpack_from('<II', d, o)
        if o + 8 + 4 * n > len(d):
            break
        brut = struct.unpack_from(f'<{n}I', d, o + 8)
        o += 8 + 4 * n
        pile = []
        for i, a in enumerate(brut):
            if a not in cache:
                cache[a] = 'systeme' if a == 0xffffffff else noms[bisect.bisect_right(adr, a) - 1]
            pile.append(cache[a])
        yield th, pile


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('exe'); ap.add_argument('piles')
    ap.add_argument('--json'); ap.add_argument('--haut', type=int, default=30)
    a = ap.parse_args()
    adr, noms = symboles(a.exe)
    total, actifs = 0, collections.Counter()
    hotes = collections.Counter()
    propre, inclus = collections.Counter(), collections.Counter()
    for f in a.piles.split(','):
        for th, pile in lire(f, adr, noms):
            total += 1
            k = next((i for i, x in enumerate(pile) if x.startswith(('fn_', 'vraie_'))), None)
            if k is None:
                hotes[tuple(pile[:4])] += 1
                continue
            jeu = []
            for x in pile: # une fonction détournée par la sonde apparaît deux fois
                if x.startswith(('fn_', 'vraie_')):
                    x = x.replace('vraie_', 'fn_')
                    if not jeu or jeu[-1] != x:
                        jeu.append(x)
            jeu = tuple(jeu)
            hote = pile[:k]
            if any('sonde' in h for h in hote):  # le coût de la sonde n'est pas du jeu
                continue
            if any(m in h for h in hote for m in ATTENTE) or jeu[0] == 'fn_0xc87c10':
                hotes[(hote[1] if len(hote) > 1 else hote[0]) if hote else 'boucle', jeu[0]] += 1
                continue
            actifs[(hote[-2] if len(hote) > 1 else hote[0]) if hote else '', jeu] += 1
    n = sum(actifs.values())
    print(f'{total} relevés, {n} actifs, {6 * n / total:.3f} coeur occupé')
    print('attente ou hors jeu :', hotes.most_common(12))
    for (h, jeu), c in actifs.items():
        propre[jeu[0]] += c
        for x in set(jeu):
            inclus[x] += c
    print('hôte en haut de pile :', [(h, round(100 * c / n, 1)) for h, c in collections.Counter({h: sum(c for (x, _), c in actifs.items() if x == h) for h in {x for x, _ in actifs}}).most_common(15)])
    print('inclus :')
    for f, c in inclus.most_common(a.haut):
        print(f'  {f:16s} {100 * c / n:5.1f}%  propre {100 * propre[f] / n:5.1f}%')
    if a.json:
        json.dump(dict(total=total, piles=[[h, list(j), c] for (h, j), c in actifs.items()]), open(a.json, 'w'))


if __name__ == '__main__':
    main()
