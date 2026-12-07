"""Рисует многомасштабные Fluent-значки документов, папки и застёжки для оболочки Windows."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont, ImageFilter

def render(name, colors, size):
    """Создаёт масштабированный силуэт; на малых размерах сохраняет крупную застёжку."""
    scale=4
    im=Image.new("RGBA",(256*scale,256*scale))

    def pts(box):return tuple(int(v*scale) for v in box)
    d=ImageDraw.Draw(im)
    d.rounded_rectangle(pts((32,32,221,226)),radius=22*scale,fill=(15,24,48,74))
    im=im.filter(ImageFilter.GaussianBlur(5*scale));d=ImageDraw.Draw(im)
    d.rounded_rectangle(pts((36,21,155,135)),radius=19*scale,fill=colors[0])
    d.rounded_rectangle(pts((36,46,219,218)),radius=22*scale,fill=colors[0])
    d.rounded_rectangle(pts((28,58,225,224)),radius=23*scale,fill=colors[1])
    d.rounded_rectangle(pts((32,61,221,220)),radius=20*scale,fill=colors[2])
    for i in range(5):
        x=146 if i%2==0 else 159
        d.rounded_rectangle(pts((x,60+i*12,x+17,70+i*12)),radius=2*scale,fill=colors[0])
    d.rounded_rectangle(pts((144,118,176,157)),radius=9*scale,fill="white")
    d.rounded_rectangle(pts((153,133,167,148)),radius=4*scale,fill=colors[1])
    if size>=32:
        font=ImageFont.truetype("C:/Windows/Fonts/seguisb.ttf",52*scale)
        d.text(pts((42,149)),name,font=font,fill="white",stroke_width=0)
    return im.resize((size,size),Image.Resampling.LANCZOS)

if __name__=="__main__":
    import struct,io
    dest=Path(__file__).resolve().parents[1]/"Zyl.Desktop/Assets";dest.mkdir(parents=True,exist_ok=True)
    for file,label,colors in [("Zip","ZIP",("#15508A","#1868B6","#297ABC")),("SevenZip","7z",("#3D2585","#6045AC","#7657CA")),("Zyl","Zyl",("#064B56","#09767D","#108990"))]:
        frames=[]
        for size in (16,20,24,32,48,64,128,256):
            img=render(label,colors,size);buf=io.BytesIO();img.save(buf,format="PNG");frames.append((size,buf.getvalue()))
        header=struct.pack("<HHH",0,1,len(frames));offset=6+16*len(frames)
        for size,data in frames:
            header+=struct.pack("<BBBBHHII",size%256,size%256,0,0,1,32,len(data),offset);offset+=len(data)
        (dest/(file+".ico")).write_bytes(header+b"".join(data for _,data in frames))
        (dest/(file+".png")).write_bytes(frames[-1][1])
