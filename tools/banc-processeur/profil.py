#!/usr/bin/env python3
"""Lit l'arbre complet d'un fichier `sample` et compte le temps propre et le temps inclus par fonction.

Usage : profil.py <sample.txt> [--thread NdJobWorker] [--exclure 0xc87c10] [--haut 40] [--json sortie]
« Sort by top of stack » tronque les fonctions rares : tout est compté depuis l'arbre.
"""
import argparse, collections, json, re

LIGNE = re.compile(r'^([ +!:|]*)(\d+) (.*)$')


def lire(chemin, filtre, exclure, ms):
    propre, inclus, bruts = collections.Counter(), collections.Counter(), collections.Counter()
    aretes = collections.Counter()
    threads = {}
    dans, pile = None, []

    def fermer(profondeur):
        while pile and pile[-1][0] >= profondeur:
            _, nom, n, enfants, ignore = pile.pop()
            reste = n - enfants
            if reste > 0 and not ignore and dans:
                chemin_noms = [p[1] for p in pile] + [nom]
                propre[nom] += reste
                threads[dans] += reste
                for x in set(chemin_noms):
                    inclus[x] += reste
                for a, b in set(zip(chemin_noms, chemin_noms[1:])):
                    aretes[a, b] += reste

    for l in open(chemin, errors='replace'):
        if l.startswith('Total number in stack'):
            break
        m = LIGNE.match(l.rstrip('\n'))
        if not m:
            continue
        prof, n, texte = len(m.group(1)), int(m.group(2)), m.group(3)
        fermer(prof)
        if texte.startswith('Thread_'):
            dans = texte if re.search(filtre, texte) else None
            if dans:
                threads[dans] = 0
                bruts[dans] = n
            continue
        if not dans:
            continue
        nom = re.split(r'  \(in | \+ ', texte)[0].strip()
        ignore = any(p[4] for p in pile) or False
        if pile:
            pile[-1][3] += n
        pile.append([prof, nom, n, 0, ignore])
        if nom in exclure:
            pile[-1][4] = 'propre'
    fermer(0)
    return propre, inclus, aretes, threads, bruts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('sample')
    ap.add_argument('--thread', default='NdJobWorker')
    ap.add_argument('--exclure', default='fn_0xc87c10')
    ap.add_argument('--haut', type=int, default=40)
    ap.add_argument('--json')
    a = ap.parse_args()
    propre, inclus, aretes, threads, bruts = lire(a.sample, a.thread, set(a.exclure.split(',')), 15)
    total = sum(propre.values())
    for t, n in threads.items():
        print(f'{n:7d} / {bruts[t]:6d}  {t}')
    print('total hors attente', total, 'fonctions', len(propre))
    c = 0
    for i, (f, n) in enumerate(propre.most_common(a.haut)):
        c += n
        print(f'{i+1:3d} {f:32s} {n:6d} {100*n/total:5.2f}% cumul {100*c/total:5.1f}%  inclus {100*inclus[f]/total:5.1f}%')
    if a.json:
        json.dump(dict(total=total, propre=propre, inclus=inclus, aretes=[[x, y, n] for (x, y), n in aretes.items()]), open(a.json, 'w'))


if __name__ == '__main__':
    main()
