#!/usr/bin/env python3
"""Table des tas de The Last of Us Remastered 1.11 (0x14A58C0, entrées de 32 octets).

tas.py poke <guest_image.bin> <tas>=<Mio>... [rendu=1280x720] [caches=4]   valeurs pour PS4_POKE, sur la sortie
tas.py releve <guest_image.bin> <jeu.log>                       tableau par tas, maximum de la session
caches : Mio de chacun des trois caches de fichiers. Un tas se nomme sans ALLOCATION_, ou par son identifiant. Ce qui est retiré à un tas va à
l'entrée FREE de son groupe : la mémoire annoncée ne change pas et FREE n'est jamais écrite.
Réglage de l'étape 2, avec le patch « Tampons de commandes » de patchs-111.xml :
  caches=4 GAME_TO_GPU_RING=120 RENDER_TO_GPU_RING=408 RESOURCES_TO_GPU_RING=98 rendu=1280x720
  SCREENSHOT_ALLOC=1 TEXTURE=750 LOADING_HEAP=320 133=500 LEVEL_BUFFER=128
"""
import re
import struct
import sys

TABLE, NOMBRE = 0x14A58C0, 149
LIBRE = {5: 12, 6: 14, 7: 16}
# Tas alloués d'un seul bloc : identifiant demandé en dernier, nom
BLOCS = {130: "anneaux processeur (GAME_TO_GPU, RENDER_TO_GPU et tas d'image)", 131: "anneau RESOURCES_TO_GPU", 152: "LOADING_HEAP"}
# Taille des trois caches de fichiers posés dans FIOS_RAM_CACHE : sound1, animstream14, texturedict1.
# L'adresse de chacun est écrite dans le code, le tas garde donc ses 144 Mio réservés.
CACHES = ((0x1163FF8, 0x1F80800), (0x1164008, 0x2000800), (0x1164018, 0x3000800))
LARGEUR, HAUTEUR = 0x116BFBC, 0x116BFDC


def table(image):
    tas = {}
    for i in range(NOMBRE):
        at = TABLE + 32 * i
        ident, groupe, taille, _, nom = struct.unpack_from("<iiQQQ", image, at)
        nom = image[nom:image.index(b"\0", nom)].decode().removeprefix("ALLOCATION_")
        tas.setdefault(ident, {"at": at, "groupe": groupe, "taille": taille, "nom": nom})
    return tas


def poke(image, args):
    tas = table(image)
    sortie = []
    for arg in args:
        nom, valeur = arg.split("=")
        if nom == "rendu":
            for at, avant, apres in zip((LARGEUR, HAUTEUR), (1920, 1080), map(int, valeur.split("x"))):
                assert struct.unpack_from("<I", image, at)[0] == avant
                sortie.append((at, avant, apres))
            continue
        if nom == "caches":
            for at, avant in CACHES:
                assert struct.unpack_from("<Q", image, at)[0] == avant
                sortie.append((at, avant, (int(valeur) << 20) + 0x800))
            continue
        ids = [int(nom)] if nom.isdigit() else [i for i, t in tas.items() if t["nom"] == nom]
        assert len(ids) == 1, f"{nom} : {len(ids)} tas"
        t = tas[ids[0]]
        libre = tas[LIBRE[t["groupe"]]]
        nouvelle = round(float(valeur) * 1048576) & ~0x3FFF
        libre["taille"] += t["taille"] - nouvelle
        assert libre["taille"] >= 0, "plus que le groupe ne contient"
        t["taille"] = nouvelle
    for t in tas.values():
        avant = struct.unpack_from("<Q", image, t["at"] + 8)[0]
        if t["taille"] != avant:
            assert avant >> 32 == t["taille"] >> 32 == 0
            sortie.append((t["at"] + 8, avant, t["taille"]))
    return sortie


def releve(image, journal):
    tas = table(image)
    maxi, pics = {}, {}
    for ligne in open(journal, errors="replace"):
        m = re.match(r"\[heap\] t=\d+ id=(\d+) area=(\d) addr=(\w+) size=(\d+) from=(\w+) touched=(\d+) nonzero=(\d+) nonzero2m=(\d+) top=(\d+)", ligne)
        if m:
            v = maxi.setdefault((int(m[2]), int(m[3], 16), int(m[4]), int(m[1])), [0] * 4)
            v[:] = map(max, v, map(int, m.group(6, 7, 8, 9)))
        m = re.match(r"\[tagged\] t=\d+ (\w+) max=(\d+) peak=(\d+)", ligne)
        if m:
            pics[m[1]] = int(m[2]) / 1024, max(int(m[3]) / 1024, pics.get(m[1], (0, 0))[1])
    print("| Tas | Groupe | Adresse | Réservé | Touché | Non vide | Non vide, blocs de 2 Mio | Fin de la dernière page non vide |")
    print("|---|---|---|---|---|---|---|---|")
    total = {}
    for (groupe, adresse, taille, ident), v in sorted(maxi.items()):
        nom = BLOCS.get(ident) or (f"{tas[ident]['nom']} ({ident})" if ident in tas else "hors table")
        print(f"| {nom} | {groupe} | {adresse:#x} | {taille/1024:.1f} | " + " | ".join(f"{x/1024:.1f}" for x in v) + " |")
        somme = total.setdefault(groupe, [0] * 3)
        for i, x in enumerate((taille, v[0], v[1])):
            somme[i] += x / 1024
    for groupe, s in total.items():
        print(f"Total groupe {groupe}, tas de 1 Mio et plus : réservé {s[0]:.0f}, touché {s[1]:.0f}, non vide {s[2]:.0f} Mio")
    for nom, (limite, pic) in pics.items():
        print(f"{nom} : pic compté par le jeu {pic:.1f} Mio sur {limite:.1f}")


if __name__ == "__main__":
    image = open(sys.argv[2], "rb").read()
    if sys.argv[1] == "poke":
        for at, avant, apres in poke(image, sys.argv[3:]):
            print(f"{at:x} {avant:x} {apres:x}")
    else:
        releve(image, sys.argv[3])
