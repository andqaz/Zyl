"""Строит ICO для ресурсов Win32 и PNG для интерфейса из одной геометрии папки с молнией."""
import colorsys
import sys
import io
import struct
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


SIZES = (16, 20, 24, 28, 32, 36, 40, 48, 56, 60, 64, 72, 80, 96, 112, 128, 144, 160, 192, 224, 256)
ASSETS = Path(__file__).resolve().parents[1] / "Zyl.Desktop/Assets"


def render(label, palette, size, kind="archive"):
    """Возвращает RGBA-кадр. Мелкие детали привязаны к сетке конечного размера."""
    scale = 4
    image = Image.new("RGBA", (size * scale, size * scale))
    draw = ImageDraw.Draw(image)
    back, front, teeth = palette

    # У системной папки в jumbo-виде есть оптические поля. У 16 px она занимает всю ширину.
    width, height = (1.0, .94) if size <= 24 else (.916, .82)

    def point(x, y):
        return (round((.5 + (x - .5) * width) * size) * scale,
                round((.49 + (y - .5) * height) * size) * scale)

    def rect(left, top, right, bottom, radius, fill):
        # Правая и нижняя границы исключаются. Прямые линии ложатся на целые пиксели.
        x0, y0 = point(left, top)
        x1, y1 = point(right, bottom)
        draw.rounded_rectangle((x0, y0, x1 - 1, y1 - 1), radius=round(radius * size * scale), fill=fill)

    if kind == "disc":
        draw.ellipse((*point(.01, .01), *point(.99, .99)), fill=back)
        draw.pieslice((*point(.055, .055), *point(.945, .945)), 215, 326, fill=teeth)
        draw.ellipse((*point(.22, .22), *point(.78, .78)), fill=front)
        draw.ellipse((*point(.405, .405), *point(.595, .595)), fill="#141823")
    else:
        if kind == "archive":
            rect(.008, .045, .51, .36, .07, back)
        rect(.008, .15, .992, .94, .07, back)
        rect(.008, .23, .992, .95, .065, front)
        if kind == "single":
            for i, length in enumerate((.68, .52, .33)):
                rect(.14, .31+i*.1, length, .36+i*.1, .016, teeth)
        else:
            for i in range(2 if size <= 24 else 4):
                x = .62 + (i % 2)*.105
                rect(x,.23+i*.07,x+.12,.30+i*.07,0,teeth)
            rect(.61,.52,.84,.72,.045,"#ffffff")
            rect(.68,.565,.77,.64,.015,back)
    if size > 24:
        font = ImageFont.truetype("C:/Windows/Fonts/segoeuib.ttf", round(size * scale * .23 * height))
        if kind == "disc":
            rect(.12,.71,.88,.97,.06,back)
        while draw.textlength(label,font=font) > width*size*scale*.85:
            font = font.font_variant(size=font.size-1)
        draw.text(point(.5,.92), label, font=font, anchor="ms", fill="#ffffff")
    return image.resize((size, size), Image.Resampling.LANCZOS)


def icon_frame(image):
    """Кодирует малые кадры в 32-битный DIB с AND-маской, крупные — в PNG с альфа-каналом."""
    size = image.width
    if size > 64:
        stream = io.BytesIO()
        image.save(stream, format="PNG")
        return stream.getvalue()

    header = struct.pack("<IiiHHIIiiII", 40, size, 2 * size, 1, 32, 0, size * size * 4, 0, 0, 0, 0)
    pixels = image.tobytes("raw", "BGRA", 0, -1)
    # Непрозрачность кодируется альфой; маска сохраняет прозрачный фон у классических потребителей ICO.
    stride = ((size + 31) // 32) * 4
    mask = bytearray(size * stride)
    alpha = image.getchannel("A").load()
    for y in range(size):
        for x in range(size):
            if alpha[x, y] == 0:
                mask[(size - 1 - y) * stride + x // 8] |= 128 >> (x % 8)
    return header + pixels + mask


def write_assets(name, label, palette, kind):
    """Записывает все кадры без повторной интерполяции и отдельный PNG для оболочки приложения."""
    frames = [icon_frame(render(label, palette, size, kind)) for size in SIZES]
    offset = 6 + len(frames) * 16
    directory = bytearray(struct.pack("<HHH", 0, 1, len(frames)))
    for size, frame in zip(SIZES, frames):
        directory.extend(struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(frame), offset))
        offset += len(frame)
    (ASSETS / (name + ".ico")).write_bytes(directory + b"".join(frames))
    (ASSETS / (name + ".png")).write_bytes(frames[-1])


if __name__ == "__main__":
    sys.path.insert(0, str(ASSETS.parents[2] / "shared"))
    from file_formats import formats

    for f in formats():
        if f.role == "alias":
            continue
        def color(light):
            rgb = colorsys.hls_to_rgb(int(f.hue)/360, light, .62)
            return tuple(round(255*v) for v in rgb)
        kind = "disc" if f.ext in ("iso", "dmg") else "single" if f.role == "single" else "archive"
        palette = (color(.22), color(.36), color(.83))
        if f.role != "edit":
            write_assets(f.asset, f.ext.upper(), palette, kind)
        icons = ASSETS.parents[2] / "unix/icons/documents"
        icons.mkdir(exist_ok=True)
        chunks = []
        with Image.open(ASSETS / (f.asset + ".ico")) as source:
            for size, tag in [(16,b"icp4"),(32,b"icp5"),(64,b"icp6"),(128,b"ic07"),(256,b"ic08"),(512,b"ic09")]:
                if size <= 256:
                    frame = source.ico.getimage((size,size))
                elif f.role != "edit":
                    frame = render(f.ext.upper(),palette,size,kind)
                else:
                    frame = source.resize((size,size),Image.Resampling.LANCZOS)
                png = io.BytesIO()
                frame.save(png,format="PNG")
                data = png.getvalue()
                chunks.append(tag + struct.pack(">I",len(data)+8) + data)
                if size in (16,32):
                    frame.save(icons / f"{f.asset}-{size}.png")
        data = b"".join(chunks)
        (icons / (f.asset + ".icns")).write_bytes(b"icns" + struct.pack(">I",len(data)+8) + data)
