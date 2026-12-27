import glob,sys
from PIL import Image
r='build/run/'+sys.argv[1]; fs=sorted(glob.glob(r+'/f*.bmp'))[:-1][-int(sys.argv[2]):]; w,h=426,320
o=Image.new('RGB',(w*3,h*max(1,(len(fs)+2)//3)))
for i,f in enumerate(fs): o.paste(Image.open(f).convert('RGB').resize((w,h)),(i%3*w,i//3*h))
o.save('build/run/look.png'); print(fs[-1])
