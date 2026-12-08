"""Строит ICO для ресурсов Win32 и PNG для интерфейса из одной геометрии папки с молнией."""
import io
import struct
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


SIZES = (16, 20, 24, 28, 32, 36, 40, 48, 56, 60, 64, 72, 80, 96, 112, 128, 144, 160, 192, 224, 256)
ASSETS = Path(__file__).resolve().parents[1] / "Zyl.Desktop/Assets"


def render(label, palette, size):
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

    rect(.008, .045, .51, .36, .07, back)
    rect(.008, .15, .992, .94, .07, back)
    rect(.008, .23, .992, .95, .065, front)
    if size <= 24:
        # У 16 px оставляем две крупные ступени и светлый бегунок шириной четыре пикселя.
        rect(.57, .23, .71, .36, 0, teeth)
        rect(.68, .36, .81, .48, 0, teeth)
        rect(.56, .50, .82, .76, .04, "#FFFFFF")
        rect(.64, .56, .75, .67, 0, back)
    else:
        for index in range(4):
            left = .61 if index % 2 == 0 else .71
            top = .23 + index * .067
            rect(left, top, left + .102, top + .054, .006, teeth)
        rect(.605, .51, .815, .72, .034, "#FFFFFF")
        rect(.665, .572, .755, .646, .012, back)
        font = ImageFont.truetype("C:/Windows/Fonts/segoeuib.ttf", round(size * scale * .29 * height))
        draw.text(point(.065, .884), label,
                  font=font, anchor="ls", fill="#FFFFFF")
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


def write_assets(name, label, palette):
    """Записывает все кадры без повторной интерполяции и отдельный PNG для оболочки приложения."""
    frames = [icon_frame(render(label, palette, size)) for size in SIZES]
    offset = 6 + len(frames) * 16
    directory = bytearray(struct.pack("<HHH", 0, 1, len(frames)))
    for size, frame in zip(SIZES, frames):
        directory.extend(struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(frame), offset))
        offset += len(frame)
    (ASSETS / (name + ".ico")).write_bytes(directory + b"".join(frames))
    (ASSETS / (name + ".png")).write_bytes(frames[-1])


if __name__ == "__main__":
    write_assets("Zip", "ZIP", ("#164878", "#2176BE", "#D4ECFF"))
    write_assets("SevenZip", "7z", ("#432876", "#704BB9", "#E8DCFF"))
    write_assets("Zyl", "Zyl", ("#06545B", "#087F87", "#BCF6EF"))
