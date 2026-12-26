# dans le conteneur : desas.sh <dossier> étages... : désassemblage Maxwell des DKSH
cd /w/$1; shift
for f in "$@"; do python3 - $f.dksh <<'P'
import sys,struct
d=open(sys.argv[1],'rb').read();h=struct.unpack_from('<6I',d);p=struct.unpack_from('<6I',d,h[4])
o=h[2]+(p[1]+80 if p[0]!=5 else p[1]);open("/tmp/c.bin","wb").write(d[o:])
print('==',sys.argv[1],'entree',p[1],'gprs',p[2],'brouillon',p[5],'code',h[3])
P
/w/envy/b/envydis/envydis -m gm107 -i -n /tmp/c.bin 2>/dev/null | sed 's/\x1b\[[0-9;]*m//g' > /w/t/$f.asm
grep -v -E "sched|nop|^ *$" /w/t/$f.asm | sed -E 's/^[0-9a-f: ]*//; s/^(\$p[0-9]|not \$p[0-9]) //' | awk '{o=$1" "($2 ~ /^(f32|u32|b32|b128|b64|b96|ca|cg|e|le|ge|lt|gt|x)$/ ? $2:""); c[o]++; n++} END{printf "total %d |",n; for(k in c) if(c[k]>n/60) printf " %s:%d",k,c[k]; print ""}'
done
