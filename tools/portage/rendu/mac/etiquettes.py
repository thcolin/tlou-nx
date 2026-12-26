#!/usr/bin/env python3
"""etiquettes.py <suite.tls> <etiquettes.bin> : ce que le GPU écrit lui-même dans la suite capturée.

Les pages capturées contiennent déjà les étiquettes que le GPU du Mac avait posées. Remises telles quelles, elles libèrent
des attentes avant l'heure. Sortie : (adresse u64, valeur u32, appel u32), l'appel de la suite qui l'écrit ; bit 31 : une date."""
import struct, sys, zlib

PAGE = 16384
mem, sortie, appel = {}, set(), 0
DATE = 1 << 31

def lire(a, n):
    r = b''
    while n:
        g = a & ~(PAGE - 1); k = min(n, g + PAGE - a)
        r += mem.get(g, b'\0' * PAGE)[a - g:a - g + k]; a += k; n -= k
    return r

def noter(a, sorte, bas, haut):
    if sorte == 1: sortie.add((a, bas, appel))
    elif sorte == 2: sortie.update({(a, bas, appel), (a + 4, haut, appel)})
    elif sorte in (3, 4): sortie.update({(a, 0, appel | DATE), (a + 4, 0, appel | DATE)})

def suivre(a, n, prof=0):
    v = struct.unpack('<%dI' % n, lire(a, n * 4)); i = 0
    while i < n:
        t = v[i]
        if t >> 30 != 3 or t == 0xFFFF1000: i += 2 + (t >> 16 & 0x3FFF) if t >> 30 == 0 and t else 1; continue
        op, k = t >> 8 & 255, (t >> 16 & 0x3FFF) + 1
        p = v[i + 1:i + 1 + k]
        if len(p) < k: return
        ad = lambda b, h: b & ~3 | (h & 0xFFFF) << 32
        if op == 0x47: noter(ad(p[1], p[2]), p[2] >> 29, p[3], p[4] if k > 4 else 0)
        elif op == 0x49: noter(ad(p[2], p[3]), p[1] >> 29, p[4], p[5] if k > 5 else 0)
        elif op == 0x48 and p[2] >> 29 == 2: noter(ad(p[1], p[2]), 2 if k > 4 else 1, p[3], p[4] if k > 4 else 0)
        elif op == 0x37 and p[0] >> 8 & 15 in (1, 2, 5) and k > 3:
            for j in range(k - 3): sortie.add((ad(p[1], p[2]) + 4 * j, p[3 + j], appel))
        elif op in (0x33, 0x3F) and prof < 4 and p[2] & 0xFFFFF: suivre(ad(p[0], p[1]), p[2] & 0xFFFFF, prof + 1)
        i += 1 + k

f = open(sys.argv[1], 'rb')
pages = []
while len(h := f.read(32)) == 32:
    genre, _, brut, taille = struct.unpack('<4Q', h)
    z = f.read(taille); o = z if brut == taille else zlib.decompress(z)
    if genre == 1: pages = struct.unpack('<%dQ' % (len(o) // 8), o)
    elif genre == 2:
        for i, a in enumerate(pages): mem[a] = o[i * PAGE:(i + 1) * PAGE]
    elif genre in (4, 5):
        d = struct.unpack('<%dQ' % (len(o) // 8), o)
        if genre == 5: suivre(d[2], d[3]); d[4] and sortie.add((d[4], d[5] & 0xFFFFFFFF, appel))
        else:
            for i in range(d[0]):
                suivre(d[1 + 4 * i], d[2 + 4 * i] // 4)
                if d[3 + 4 * i]: suivre(d[3 + 4 * i], d[4 + 4 * i] // 4)
    if genre not in (1, 2, 100): appel += 1
with open(sys.argv[2], 'wb') as s:
    for e in sorted(sortie): s.write(struct.pack('<QII', *e))
print(len(sortie), 'écritures du GPU,', len({a for a, _, _ in sortie}), 'mots,', len({a // PAGE for a, _, _ in sortie}), 'pages')
