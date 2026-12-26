# planche.py <sortie.png> <image>... : images côte à côte (deux par ligne), avec l'écart moyen à la première
import sys
from PIL import Image,ImageChops,ImageStat,ImageDraw
L=[Image.open(f).convert('RGB').resize((1280,720)) for f in sys.argv[2:]]
o=Image.new('RGB',(1280,360*((len(L)+1)//2)))
for i,m in enumerate(L):
    d=ImageStat.Stat(ImageChops.difference(L[0],m)).mean
    print(sys.argv[2+i].split('/')[-1],'écart moyen',' '.join('%.2f'%x for x in d))
    o.paste(m.resize((640,360)),(i%2*640,i//2*360))
o.save(sys.argv[1])
