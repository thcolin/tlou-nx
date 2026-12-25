#!/usr/bin/env python3
"""Convertit les temps du banc en millisecondes de jeu par image.

Usage : bilan.py <prise> <resultats-mac.csv> [<resultats-switch.csv>] [--detail] [--sans 0xc25cd0]
<prise> contient uni/ et mil/, avec piles.json et compte.txt (voir scenes.sh).

Pour chaque fonction f d'une scène :
  temps(f)  = chaud(f) + a(f) x (froid(f) - chaud(f)), moyennes des captures pondérées par leur poids
  a(f)      = place du jeu entre chaud et froid, mesurée sur le Mac : (jeu(f) - chaud(f)) / (froid(f) - chaud(f)) avec
              le code PS4Recomp, le seul chronométré à la fois dans le jeu et dans le banc
Par image : somme des appels(f) x temps(f), divisée par la part du travail du jeu que ces fonctions couvrent.
--sans 0xc25cd0 : sans la fonction en 256 bits que x64recomp laisse en mémoire, et qu'un vrai portage réécrirait.
Le jeu tourne à 60 images par seconde pendant le relevé.
"""
import argparse, collections, csv, json, os
from couvrir import ATTENTE_ACTIVE, DORT, MOTEUR

IPS = 60


def lire_csv(chemin):
    t = collections.defaultdict(lambda: collections.defaultdict(list))  # version -> (scène, fonction) -> lignes
    for l in csv.DictReader(x for x in open(chemin) if not x.startswith('#')):
        if l['chaud_ns']:
            t[l['version']][int(l['scene']), l['fonction']].append(l)
    return t


def compte(chemin):
    d, s = {}, 1
    for l in open(chemin):
        p = l.split()
        if p[0] == '#':
            s = float(p[2])
        elif int(p[1]):
            d[p[0]] = (int(p[1]) / s / IPS, float(p[2]) / int(p[1]))  # appels par image, ns par appel
    return d


def moyenne(l, champ):
    p = sum(float(x['poids']) for x in l)
    return sum(float(x[champ]) * float(x['poids']) for x in l) / p


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('prise'); ap.add_argument('mac'); ap.add_argument('switch', nargs='?'); ap.add_argument('--detail', action='store_true')
    ap.add_argument('--sans', default='', help='fonctions à traiter comme non couvertes, séparées par des virgules')
    a = ap.parse_args()
    temps = lire_csv(a.mac)
    if a.switch:
        temps.update(lire_csv(a.switch))
    for num, nom in enumerate(('uni', 'mil')):
        if not os.path.exists(f'{a.prise}/{nom}/piles.json'):
            continue
        cpt = compte(f'{a.prise}/{nom}/compte.txt')

        def de(v, f):  # à défaut, les captures de la même fonction dans l'autre scène
            return temps[v].get((num, f)) or temps[v].get((1 - num, f)) or []
        prises = {f for f in cpt if all(de(v, f) for v in temps)} - set(a.sans.split(','))
        total = couvert = 0
        for h, j, n in json.load(open(f'{a.prise}/{nom}/piles.json'))['piles']:
            if h in DORT or j[0] in ATTENTE_ACTIVE or j[0] in MOTEUR:
                continue
            total += n
            couvert += n * any('0x' + x[5:] in prises for x in j)
        c = couvert / total
        place = {}
        for f in prises:
            pc, pf = moyenne(de('ps4recomp', f), 'chaud_ns'), moyenne(de('ps4recomp', f), 'froid_ns')
            place[f] = min(1, max(0, (cpt[f][1] - pc) / (pf - pc))) if pf > pc else 0
        jeu = sum(cpt[f][0] * cpt[f][1] for f in prises) / 1e6
        print(f'== {nom} : {len(prises)} fonctions, {sum(len(de("x64recomp", f)) for f in prises)} captures, {100 * c:.1f}% du travail')
        print(f'   dans le jeu, sur Mac : {jeu / c:.1f} ms par image')
        for v in temps:
            def somme(k):  # k multiplie la part froide
                return sum(cpt[f][0] * (moyenne(de(v, f), 'chaud_ns') + min(1, k * place[f]) *
                                        max(0, moyenne(de(v, f), 'froid_ns') - moyenne(de(v, f), 'chaud_ns'))) for f in prises) / 1e6 / c
            print(f'   {v:10s} ms par image : tout chaud {somme(0):6.1f}   estimation {somme(1):6.1f}   part froide doublée {somme(2):6.1f}   tout froid {somme(1e9):6.1f}')
        if a.detail:
            for f in sorted(prises, key=lambda f: -cpt[f][0] * cpt[f][1])[:40]:
                print(f'   {f:9s} {cpt[f][0]:8.1f} appels  {cpt[f][0] * cpt[f][1] / 1e3:7.1f} us par image  place {place[f]:.2f}  jeu {cpt[f][1] / 1e3:6.2f}  ' +
                      '  '.join(f'{v} {moyenne(de(v, f), "chaud_ns") / 1e3:.2f}-{moyenne(de(v, f), "froid_ns") / 1e3:.2f}' for v in temps), len(de('x64recomp', f)))


if __name__ == '__main__':
    main()
