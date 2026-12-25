#!/usr/bin/env python3
"""Compare des variantes du code traduit, en ms par image.

Usage : comparer.py <prise> <mac.csv> <variantes.csv>... [--ref ref] [--console <resultats.csv>] [--moitie 0|1] [--detail N]
Le premier <mac.csv> donne la place du jeu entre chaud et froid, comme dans bilan.py.
--console : les CSV viennent du Mac ; le temps attendu sur la console est celui qu'elle a mesuré pour la même
            fonction, multiplié par le rapport variante sur référence. La part froide n'est réduite que par le chaud.
--memes   : vérifie que chaque capture a rendu, sur la console, le même résultat au bit près que dans ces CSV du Mac.
--moitie  : ne garde que les captures de numéro pair (0) ou impair (1). Le PGO apprend sur les paires.
"""
import argparse, collections, json
from bilan import ATTENTE_ACTIVE, DORT, MOTEUR, compte, lire_csv, moyenne


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('prise'); ap.add_argument('mac'); ap.add_argument('csv', nargs='+')
    ap.add_argument('--ref', default='ref'); ap.add_argument('--console'); ap.add_argument('--memes', nargs='*', default=[]); ap.add_argument('--moitie', type=int); ap.add_argument('--detail', type=int, default=0)
    a = ap.parse_args()
    mac = lire_csv(a.mac)['ps4recomp']
    t = {}
    for c in a.csv:
        for v, d in lire_csv(c).items():
            for l in d.values():
                if a.moitie is not None:
                    l[:] = [x for x in l if int(x['capture']) % 2 == a.moitie]
            t[v] = d
    faux = {v: sum(x['differences'] != '0' for l in d.values() for x in l) for v, d in t.items()}
    if a.memes:
        mac_e = {(v, x['capture']): x['empreinte'] for c in a.memes for v, d in lire_csv(c).items() for l in d.values() for x in l}
        for v, d in t.items():
            e = [mac_e.get((v, x['capture'])) == x['empreinte'] for l in d.values() for x in l]
            print(f'{v} : {sum(e)} captures sur {len(e)} identiques au Mac')
    con = lire_csv(a.console)['switch'] if a.console else None
    for num, nom in enumerate(('uni', 'mil')):
        cpt = compte(f'{a.prise}/{nom}/compte.txt')
        de = lambda d, f: d.get((num, f)) or d.get((1 - num, f)) or []  # noqa: E731
        prises = {f for f in cpt if de(mac, f) and all(de(d, f) for d in t.values())}
        total = couvert = 0
        for h, j, n in json.load(open(f'{a.prise}/{nom}/piles.json'))['piles']:
            if h in DORT or j[0] in ATTENTE_ACTIVE or j[0] in MOTEUR:
                continue
            total += n
            couvert += n * any('0x' + x[5:] in prises for x in j)
        c = couvert / total
        cout = collections.defaultdict(dict)
        # sous 100 ns, l'horloge du Mac ne départage rien : le gain moyen des autres fonctions s'applique
        sur = [f for f in prises if con and moyenne(de(t[a.ref], f), 'chaud_ns') >= 100]
        commun = {v: sum(cpt[f][0] * moyenne(de(d, f), 'chaud_ns') for f in sur) / max(1e-9, sum(cpt[f][0] * moyenne(de(t[a.ref], f), 'chaud_ns') for f in sur)) for v, d in t.items()}
        for f in prises:
            pc, pf = moyenne(de(mac, f), 'chaud_ns'), moyenne(de(mac, f), 'froid_ns')
            place = min(1, max(0, (cpt[f][1] - pc) / (pf - pc))) if pf > pc else 0
            for v, d in t.items():
                ch, fr = moyenne(de(d, f), 'chaud_ns'), moyenne(de(d, f), 'froid_ns')
                if con:
                    rc = moyenne(de(t[a.ref], f), 'chaud_ns')
                    ch2, fr2 = moyenne(de(con, f), 'chaud_ns'), moyenne(de(con, f), 'froid_ns')
                    gain = ch2 * (ch / rc if rc >= 100 else commun[v]) - ch2
                    ch, fr = ch2 + gain, fr2 + gain
                k = cpt[f][0] / 1e6 / c
                cout[f][v] = (k * ch, k * (ch + place * max(0, fr - ch)))
        print(f'== {nom} : {len(prises)} fonctions, {100 * c:.0f}% du travail' + (', attendu sur la console' if con else ''))
        ref = [sum(x[a.ref][i] for x in cout.values()) for i in (0, 1)]
        for v in t:
            s = [sum(x[v][i] for x in cout.values()) for i in (0, 1)]
            print(f'   {v:14s} chaud {s[0]:6.2f} ({100 * s[0] / ref[0] - 100:+5.1f}%)   estimation {s[1]:6.2f} ({100 * s[1] / ref[1] - 100:+5.1f}%)   différences {faux[v]}')
        for f in sorted(cout, key=lambda f: -cout[f][list(t)[-1]][1])[:a.detail]:
            print(f'   {f:9s}' + ''.join(f'  {v} {cout[f][v][1]:.3f}' for v in t))


if __name__ == '__main__':
    main()
