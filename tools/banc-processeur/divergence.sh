#!/bin/bash
# Trouve la première instruction x86 qui accède à une autre adresse dans deux versions du code traduit.
# Usage : divergence.sh <etape1> <captures.bin> <numéro> <version A élaguée> <version B élaguée>
set -eu
ici=$(cd "$(dirname "$0")" && pwd); e=$1
python3 -I "$ici/captures.py" "$2" --seule "$3" --sortie "$e/trace/une.bin" > /dev/null
for t in "$4" "$5"; do
  b=$e/trace/$(basename "$t"); mkdir -p "$b"
  python3 "$ici/mac/vers-clang.py" "$t" "$b/src"
  printf '#!/bin/sh\no=%s/$(basename "$1" .c).o\n[ "$o" -nt "$1" ] || exec clang -O1 -w -mcpu=apple-m1 -DBANC_TRACE -ffp-contract=off -fno-strict-aliasing -I%s/OlympusPort-banc/switch/include -I%s/commun -I%s/src -c "$1" -o "$o"\n' "$b" "$e" "$ici" "$b" > "$b/cc.sh"
  ls "$b"/src/*.c "$ici"/commun/{soutien,rejoue}.c "$ici/mac/trace.c" | xargs -P 6 -n 1 sh "$b/cc.sh"
  clang "$b"/*.o -lm -o "$b/trace"
  SORTIE=$b/acces.bin "$b/trace" "$e/trace/une.bin" 2>/dev/null | tail -12 || true
done
python3 -I - "$e/trace/$(basename "$4")/acces.bin" "$e/trace/$(basename "$5")/acces.bin" <<'P'
import struct, sys
a, b = [list(struct.iter_unpack('<4I', open(x, 'rb').read())) for x in sys.argv[1:3]]
print(len(a), len(b), 'accès')
i = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), None)
if i is None:
    print('mêmes accès')
else:
    for k in range(max(0, i - 12), i + 3):
        print('   '.join(f'{x[k][0]:7x} {x[k][1] << 32 | x[k][2]:12x}' for x in (a, b)), '<<<' if k == i else '')
P
