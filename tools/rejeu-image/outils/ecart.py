# ecart.py <a> <b> <sortie> : a, b et leur écart multiplié par 8, l'un sous l'autre
import sys
from PIL import Image,ImageChops
a,b=[Image.open(f).convert('RGB') for f in sys.argv[1:3]]
d=ImageChops.difference(a,b).point(lambda x:min(255,x*8))
o=Image.new('RGB',(1280,1080))
for i,m in enumerate((a,b,d)): o.paste(m.resize((640,360)),(0 if i<2 else 320,360*2 if i==2 else 0)) if i!=1 else o.paste(m.resize((640,360)),(640,0))
o.paste(d.resize((1280,720)),(0,360)); o.save(sys.argv[3])
