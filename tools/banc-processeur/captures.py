#!/usr/bin/env python3
"""Décrit, fusionne et réduit des fichiers de captures.

Usage : captures.py <fichier>... [--sortie <fichier>] [--garder <resultats.csv>] [--max-mio N]
--garder ne prend que les captures que x64recomp et PS4Recomp rendent à l'identique, dans l'ordre des fichiers.
"""
import argparse, collections, csv, struct

TETE = struct.Struct('<QQIIII16QQ512s16Q32sIfQ')


def lire(chemin):
    d = open(chemin, 'rb').read()
    o = 0
    while o < len(d):
        t = TETE.unpack_from(d, o)
        assert t[0] == 0x31434e4142554c54, chemin
        n, w = t[3], t[4]
        adr = struct.unpack_from(f'<{n}Q', d, o + TETE.size)
        fin = o + TETE.size + 8 * n + 4096 * (n + w)
        yield dict(fonction=t[1], scene=t[2], pages=adr, ecrites=w, lignes=t[5], identique=t[-3], ns=t[-1], brut=d[o:fin])
        o = fin


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('fichiers', nargs='+'); ap.add_argument('--sortie'); ap.add_argument('--garder'); ap.add_argument('--seule', type=int)
    a = ap.parse_args()
    l = [c for f in a.fichiers for c in lire(f)]
    if a.seule is not None:
        l = [l[a.seule]]
    if a.garder:
        bon = collections.defaultdict(set)
        for r in csv.DictReader(open(a.garder)):
            if r['differences'] == '0':
                bon[int(r['capture'])].add(r['version'])
        l = [c for i, c in enumerate(l) if len(bon[i]) == 2]
    p = {x & ~1 for c in l for x in c['pages']}
    print(len(l), 'captures,', len({c['fonction'] for c in l}), 'fonctions,', sum(len(c['brut']) for c in l) >> 20, 'Mio,', len(p), 'pages,',
          len({x >> 21 for x in p}), 'blocs de 2 Mio, adresses', hex(min(p)), 'à', hex(max(p)))
    print('comme dans le jeu :', sum(c['identique'] for c in l), 'sur', len(l))
    print('lignes de 64 octets par capture, médiane', sorted(c['lignes'] for c in l)[len(l) // 2], 'max', max(c['lignes'] for c in l))
    r = collections.Counter(x >> 36 for x in p)
    print('pages par tranche de 64 Gio :', {hex(k << 36): v for k, v in sorted(r.items())})
    if a.sortie:
        with open(a.sortie, 'wb') as f:
            for c in l:
                f.write(c['brut'])


if __name__ == '__main__':
    main()
