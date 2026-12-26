#!/usr/bin/env python3
"""fusionner.py <sortie.rnd> <entrée.rnd>... : un seul pack de shaders, sans doublon."""
import struct, sys

TETE, vus, blocs = struct.Struct('<Q6I'), set(), []
for nom in sys.argv[2:]:
    d = open(nom, 'rb').read()
    magie, n = struct.unpack_from('<II', d)
    assert magie == 0x31444E52, nom
    for i in range(n):
        h, stade, objet, etage, lot, position, glsl = TETE.unpack_from(d, 8 + i * TETE.size)
        o = d[position:position + (objet + 3 & ~3) + etage + lot]
        if (h, stade, o) not in vus:
            vus.add((h, stade, o)); blocs.append((h, stade, objet, etage, lot, glsl, o))
blocs.sort(key=lambda b: b[:2])
at = 8 + TETE.size * len(blocs)
with open(sys.argv[1], 'wb') as s:
    s.write(struct.pack('<II', 0x31444E52, len(blocs)))
    for h, stade, objet, etage, lot, glsl, o in blocs:
        s.write(TETE.pack(h, stade, objet, etage, lot, at, glsl)); at += len(o)
    for b in blocs: s.write(b[6])
print(len(blocs), 'étages,', len({b[:2] for b in blocs}), 'programmes,', at >> 10, 'Kio')
