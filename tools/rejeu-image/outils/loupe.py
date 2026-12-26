# loupe.py <sortie> <x> <y> <images>... : un quart d'image agrandi deux fois
import sys
from PIL import Image
o,x,y,L=sys.argv[1],int(sys.argv[2]),int(sys.argv[3]),sys.argv[4:]
r=Image.new('RGB',(1290,432*((len(L)+1)//2)))
for i,f in enumerate(L): r.paste(Image.open(f).convert('RGB').crop((x,y,x+320,y+214)).resize((640,428),0),(i%2*645,i//2*432))
r.save(o)
