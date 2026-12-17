import json,sys
from PIL import Image
ART='/data/data/com.termux/files/home/projects/notebook/mod/resources/minecraft_resource_packs/notebook/textures/notebook/'
S=3
font=Image.open(ART+'font/default8.png').convert('RGBA')
def gw(cp):
    cx=(cp%16)*8; cy=(cp//16)*12; mx=-1
    for x in range(8):
        for y in range(12):
            if font.getpixel((cx+x,cy+y))[3]>0: mx=max(mx,x)
    return 3 if (mx<0 and cp==32) else mx+1
def tex(path):
    n=path.split('/')[-1]; im=Image.open(ART+n+'.png').convert('RGBA')
    try: j=json.load(open(ART+n+'.json')); b=j['nineslice_size']
    except Exception: b=None
    return im,b
def nine(im,b,w,h):
    sw,sh=im.size; c=b*S; out=Image.new('RGBA',(w,h))
    def piece(box,size): return im.crop(box).resize(size,Image.NEAREST)
    xs=[0,b,sw-b,sw]; ys=[0,b,sh-b,sh]; dx=[0,c,w-c,w]; dy=[0,c,h-c,h]
    for i in range(3):
        for j in range(3):
            tw,th=dx[i+1]-dx[i],dy[j+1]-dy[j]
            if tw>0 and th>0: out.paste(piece((xs[i],ys[j],xs[i+1],ys[j+1]),(tw,th)),(dx[i],dy[j]))
    return out
def glyph(cp,color):
    if cp<32 or cp>126: cp=63
    w=gw(cp)
    if w<=0: return None
    cx=(cp%16)*8; cy=(cp//16)*12+3
    g=font.crop((cx,cy,cx+w,cy+8)); r,gr,b=(color>>16)&255,(color>>8)&255,color&255
    px=g.load()
    for y in range(8):
        for x in range(w):
            a=px[x,y][3]; px[x,y]=(r,gr,b,a)
    return g.resize((w*S,8*S),Image.NEAREST)
canvas=Image.new('RGBA',(1600,720),(112,160,80,255))
# fake game backdrop: sky + grass
for y in range(720):
    for x in range(0,1600,8): pass
bg=Image.new('RGBA',(1600,720),(135,190,235,255)); bg.paste(Image.new('RGBA',(1600,360),(95,150,60,255)),(0,360)); canvas=bg
for line in open('/tmp/prev/ops.tsv'):
    k,x,y,w,h,col,tx,sl,text=line.rstrip('\n').split('\t')
    x,y,w,h=float(x),float(y),float(w),float(h); col=int(col,16)
    if k=='fill':
        ov=Image.new('RGBA',(max(1,int(w)),max(1,int(h))),((col>>16)&255,(col>>8)&255,col&255,(col>>24)&255)); canvas.alpha_composite(ov,(int(x),int(y)))
    elif k=='image':
        im,b=tex(tx)
        if sl=='1': im=nine(im,b,int(round(w)),int(round(h))) if b else im.resize((int(w),int(h)),Image.NEAREST); canvas.alpha_composite(im,(int(x),int(y)))
        else:
            im=im.resize((im.width*S,im.height*S),Image.NEAREST); canvas.alpha_composite(im,(int(x+(w-im.width)/2),int(y+(h-im.height)/2)))
    else:
        pen=x
        for ch in text:
            g=glyph(ord(ch),col)
            if g: canvas.alpha_composite(g,(int(pen),int(y)))
            pen+=(gw(ord(ch) if 32<=ord(ch)<=126 else 63)+1)*S
canvas.convert('RGB').save('../preview.png')
