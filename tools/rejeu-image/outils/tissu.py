#!/usr/bin/env python3
# tissu.py <dossier glsl> <sortie.cpp> : les calculs de tissu traduits, en C++ pour le Mac ou Linux, une fibre par invocation
import re,sys
d,o=sys.argv[1:3]
passes=[l.split() for l in open(d+'/tissu.txt')]
print('#include "tissu.h"',file=(f:=open(o,'w')))
for n in sorted({p[1] for p in passes},key=int):
    s=open(f'{d}/{int(n):04d}.comp').read()
    taille=re.search(r'local_size_x = (\d+)',s)[1]
    partage=re.search(r'shared uint shared_mem_u32\[(\d+)\]',s)[1]
    s=re.sub(r'(?m)^#.*$','',s)
    s=re.sub(r'(?ms)^(bool|uint|uvec4) subgroup.*?\}\n','',s)
    s=re.sub(r'(?m)^layout\(local.*$','',s)
    s=re.sub(r'(?ms)^layout\(binding = (\d+), std430\)([^{]*)\{\s*\w+ data\[\];\s*\} (\w+);',lambda m:f'Tampon<{m[1]}, {int("coherent" not in m[2])}> {m[3]};',s)
    s=re.sub(r'(?m)^layout\(binding = \d+, std140\) uniform \w+ \{ uvec4 (\w)\[\d+\]; \} (\w+);',r'struct { const uvec4* \1 = bloc_\2; } \2;',s)
    s=re.sub(r'(?ms)^layout\(binding = 0, std140\) uniform AuxData.*?\} push_data;','struct { const uvec4* buf_sizes = bloc_tailles; } push_data;',s)
    s=re.sub(r'(?m)^shared.*$','',s)
    s=re.sub(r'\(subgroupBallot\((.+?)\)\.xy\)\.x',r'ballot(\1)',s)
    s=re.sub(r'\bfloat\b','fl',s)
    s=re.sub(r'(?<![\w.])(\d+\.\d+(e[-+]?\d+)?)',r'fl(\1)',s)
    s=s.replace('void main()','void main_()')
    f.write(f'struct Etage{n} : Invocation {{\n{s}\n}};\nstatic void Lancer{n}() {{ Groupe<Etage{n}>({taille}, {partage}); }}\n')
f.write('void Lancer(int n) { switch (n) {'+''.join(f' case {n}: return Lancer{n}();' for n in sorted({p[1] for p in passes}))+' } }\n')
