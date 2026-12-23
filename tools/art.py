import sys
from PIL import Image
a=Image.open(sys.argv[1]).convert('RGB'); w,h=a.size; ch=round(w*9/16); top=int(h*0.064); print(a.size,'crop',top,top+ch)
a.crop((0,top,w,top+ch)).resize((1920,1080),Image.LANCZOS).save('art/PIC1.PNG',optimize=True)
m=Image.open(sys.argv[2]).convert('RGBA'); print(m.size, m.getpixel((2,2))); m=m.crop(m.getbbox())
def fit(W,H,room):
    bg=Image.new('RGBA',(W,H),(255,255,255,255)); s=min(W/m.width,H/m.height)*room; k=m.resize((round(m.width*s),round(m.height*s)),Image.LANCZOS)
    bg.alpha_composite(k,((W-k.width)//2,(H-k.height)//2)); return bg.convert('RGB')
fit(320,176,0.94).save('art/ICON0.PNG',optimize=True); fit(512,512,0.92).save('art/discord.png',optimize=True)
s=Image.new('RGB',(1300,540),(40,40,40)); s.paste(Image.open('art/PIC1.PNG').resize((960,540)),(0,0)); s.paste(Image.open('art/ICON0.PNG'),(970,10)); s.paste(Image.open('art/discord.png').resize((300,300)),(970,210)); s.save('ref/art-sheet.png')
