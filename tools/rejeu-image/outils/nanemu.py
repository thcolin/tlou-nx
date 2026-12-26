# Ryujinx rend NaN là où FMNMX rend l'autre opérande : min, max et clamp réécrits en entiers, pour l'émulateur seulement
import sys,glob,re
D='''#define GOW3_FMZ 1
bool ennan(float a) { return (floatBitsToUint(a) & 2147483647u) > 2139095040u; }
float tmax(float a, float b) { return ennan(a) ? b : ennan(b) ? a : max(a, b); }
float tmin(float a, float b) { return ennan(a) ? b : ennan(b) ? a : min(a, b); }
float tclamp(float a, float b, float c) { return tmin(tmax(a, b), c); }
int tmax(int a, int b) { return max(a, b); }
uint tmax(uint a, uint b) { return max(a, b); }
int tmin(int a, int b) { return min(a, b); }
uint tmin(uint a, uint b) { return min(a, b); }
int tclamp(int a, int b, int c) { return clamp(a, b, c); }
uint tclamp(uint a, uint b, uint c) { return clamp(a, b, c); }
'''
for f in glob.glob(sys.argv[1]+'/*.*'):
    if f.split('.')[-1] not in('vert','frag','comp'):continue
    s=open(f).read()
    if 'float tmax(' in s or '#define GOW3_FMZ 1\n' not in s:continue
    n=re.sub(r'(?<![A-Za-z_0-9])(max|min|clamp)\(',r't\1(',s)
    n=re.sub(r'(shared_mem_u32\[.+?\]) = uint\(subgroupAny\((\w+)\)\);',r'{ \1 = 0u; barrier(); if (\2) { atomicOr(\1, 1u); } } // lavapipe : sous-groupes de 4',n)
    n=re.sub(r'(shared_mem_u32\[.+?\]) = \(subgroupBallot\((.+?)\)\.xy\)\.x;',r'{ \1 = 0u; barrier(); if (\2) { atomicOr(\1, 1u << (gl_LocalInvocationIndex & 31u)); } }',n)
    if n!=s: open(f,'w').write(n.replace('#define GOW3_FMZ 1\n',D,1))
