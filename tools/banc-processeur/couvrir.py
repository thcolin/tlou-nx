#!/usr/bin/env python3
"""Choisit les fonctions à capturer d'après les piles : la plus haute de chaque pile dont tout le sous-arbre est
du calcul (ni attente, ni appel au système).

Usage : couvrir.py <piles.json>[,<piles.json>...] [--refus <fichier d'adresses>] [--haut 60] [--sortie <fichier>]
"""
import argparse, collections, json
from pathlib import Path

PURS = {'', 'systeme', 'recomp_indirect_call', 'recomp_indirect_jump', 'recomp_call_shim', 'shim_memset', 'shim_memcpy', 'shim_memmove',
        '_platform_memmove', 'recomp_spin_pause',
        'shim_scePthreadMutexLock', 'shim_scePthreadMutexUnlock', 'shim_pthread_mutex_lock', 'shim_pthread_mutex_unlock',
        'shim_strlen', 'shim_strncpy', 'shim_strcmp', 'gm_lock', 'gm_unlock', 'recomp_enter_guest'}
DORT = {'shim_sceKernelUsleep', 'shim_scePthreadCondWait', 'shim_scePthreadYield',
        'shim_scePthreadCondTimedwait', 'shim_sceKernelWaitSema', 'shim_sceKernelWaitEqueue', 'shim_sceKernelWaitEventFlag', 'shim_sceKernelNanosleep'}
MOTEUR = {'fn_0xc87c10', 'fn_0xc6a050'}
# boucles d'attente active du gestionnaire de tâches
ATTENTE_ACTIVE = {'fn_0xc817b0', 'fn_0xc81960', 'fn_0xc829b0', 'fn_0xc81c40'}


def charger(chemins):
    piles = collections.Counter()
    for c in chemins.split(','):
        for h, j, n in json.load(open(c))['piles']:
            piles[h, tuple(j)] += n
    return piles


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('piles'); ap.add_argument('--refus'); ap.add_argument('--haut', type=int, default=60); ap.add_argument('--sortie')
    a = ap.parse_args()
    refus = set()
    if a.refus:
        refus = {'fn_' + l.split()[0] for l in Path(a.refus).read_text().split('\n') if l.strip() and l[0] != '#'}
    piles = charger(a.piles)
    travail = {k: n for k, n in piles.items() if k[0] not in DORT and k[1][0] not in ATTENTE_ACTIVE and k[1][0] not in MOTEUR}
    impur, inclus = set(refus) | MOTEUR | ATTENTE_ACTIVE, collections.Counter()
    motif = {}
    for (h, j), n in piles.items():
        mauvais = h not in PURS or h in DORT or bool(set(j) & ATTENTE_ACTIVE)
        for f in set(j):
            inclus[f] += n
            if mauvais:
                impur.add(f); motif.setdefault(f, collections.Counter())[h or j[0]] += n
    # une fonction refusée rend ses appelantes impures
    for (h, j), n in piles.items():
        for i, f in enumerate(j):
            if f in refus:
                impur.update(j[i:])
    total = sum(travail.values())
    choix, reste = collections.Counter(), collections.Counter()
    for (h, j), n in travail.items():
        f = next((x for x in reversed(j) if x not in impur), None)
        if f and h in PURS:
            choix[f] += n
        else:
            reste[h, j[0]] += n
    print(f'travail : {total} relevés ; couvrable {100 * sum(choix.values()) / total:.1f}% par {len(choix)} fonctions')
    c = 0
    lignes = []
    for i, (f, n) in enumerate(choix.most_common(a.haut)):
        c += n
        lignes.append(f'{f[3:]} {n / total:.5f}')
        if i % 1 == 0:
            print(f'{i + 1:3d} {f:14s} {100 * n / total:5.2f}% cumul {100 * c / total:5.1f}%')
    print('non couvert :', [(k, round(100 * n / total, 1)) for k, n in reste.most_common(15)])
    if a.sortie:
        Path(a.sortie).write_text('\n'.join(lignes) + '\n')


if __name__ == '__main__':
    main()
