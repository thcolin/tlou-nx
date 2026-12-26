import sys,re,collections
f,j=sys.argv[1:3]
gpu={}
for l in open(j,errors='replace'):
    m=re.search(r'GPU\s+([\d.]+) ms\s+groupe\s+(\d+)',l)
    if m: gpu[int(m[2])]=float(m[1])
g=collections.OrderedDict()
for l in open(f):
    if l[0]=='#': continue
    m=re.match(r'(\d+) (-?\d+) (-?\d+) g(\d+) (\w+)( B)? lit(.*) ecrit(.*) n(\d+) dim (.*)',l)
    p,vs,ps,n,t,b,lit,ec,cnt,dim=m.groups();n=int(n)
    q=g.setdefault(n,dict(p=p,t=t,k=0,b=0,vs=collections.Counter(),ps=collections.Counter(),lit=set(),ec=set(),n=0,dim=dim))
    q['k']+=1;q['b']+=bool(b);q['vs'][vs]+=1;q['ps'][ps]+=1;q['lit']|=set(lit.split());q['ec']|=set(ec.split());q['n']+=int(cnt)
for n,q in g.items():
    print(f"g{n:<3} {gpu.get(n,0):6.2f} p{q['p']:<5}{q['t'][:4]} x{q['k']:<4} bar{q['b']:<3} vs{len(q['vs'])}:{q['vs'].most_common(1)[0][0]} ps{len(q['ps'])}:{q['ps'].most_common(1)[0][0]} tri{q['n']//3} dim[{q['dim'].strip()}] lit {' '.join(sorted(q['lit']))} -> {' '.join(sorted(q['ec']))}")
