"""Готовит ресурсы значка приложения из утверждённого изображения бегунка.
Для меню и заголовков использует оптический вариант с укрупнёнными зубьями.
"""
import io
import struct
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

from archive_icons import ASSETS, SIZES, icon_frame

ICONS = Path(__file__).resolve().parents[2] / "unix/icons"


def small_slider(size):
    """Рисует сокращённую гребёнку и сквозное отверстие в координатах сетки 32 px."""
    grid = 4
    layer = Image.new("RGBA", (32 * grid, 32 * grid))
    pen = ImageDraw.Draw(layer)

    def shape(points, color):
        pen.polygon([(round(x * grid), round(y * grid)) for x, y in points], fill=color)

    shape([(2, 3), (6, 1), (13, 9), (19, 8), (24, 0), (28, 2),
           (22, 14), (18, 19), (18, 31), (10, 31), (10, 18)], "#68445D")
    teeth = 2 if size <= 20 else 3
    for n in range(teeth):
        t = n / max(1, teeth - 1)
        for x, y in [(5 + 4*t, 2 + 5*t), (23 - 3*t, 1 + 5*t)]:
            shape([(x,y), (x+3,y+1), (x+2,y+3), (x-1,y+2)], "#FFE4BD")
    for n in range(3 if size <= 20 else 4):
        x, y = 11 + n % 2 * 2, 20 + n * (3.5 if size <= 20 else 2.8)
        shape([(x,y), (x+4,y), (x+4,y+2), (x,y+2)], "#F7DAB9")
    shape([(7,11),(9,8),(19,7),(22,9),(22,13),(18,19),(12,20),(8,17)], "#C995A1")
    shape([(12,12),(17,10),(19,12),(17,16),(14,17)], "#634356")
    shape([(14,13),(17,12),(29,23),(30,25),(26,29),(23,29),(14,16)], "#FFD5A7")
    shape([(22,21),(26,24),(24,26),(21,23)], (0,0,0,0))
    return layer.resize((size,size), Image.Resampling.LANCZOS)


def main():
    """Записывает Windows ICO, комплект PNG hicolor и многомасштабный ICNS."""
    master = Image.open(ICONS / "zipper-master.png").convert("RGBA")
    frames = {}
    for size in sorted(set(SIZES) | {512, 1024}):
        frame = small_slider(size) if size <= 32 else master.resize((size,size), Image.Resampling.LANCZOS)
        if 32 < size <= 96:
            frame = frame.filter(ImageFilter.UnsharpMask(0.6, 90, 3))
        frames[size] = frame
    payloads = [icon_frame(frames[size]) for size in SIZES]
    offset = 6 + len(SIZES)*16
    directory = bytearray(struct.pack("<HHH", 0, 1, len(SIZES)))
    for size, payload in zip(SIZES, payloads):
        directory.extend(struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(payload), offset))
        offset += len(payload)
    (ASSETS / "Zyl.ico").write_bytes(directory + b"".join(payloads))
    frames[256].save(ASSETS / "Zyl.png")
    for size in [16, 24, 32, 48, 64, 128, 256, 512]:
        frames[size].save(ICONS / f"zyl-{size}.png", optimize=True)
    chunks = []
    for kind,size in [(b"icp4",16),(b"icp5",32),(b"icp6",64),(b"ic07",128),(b"ic08",256),
                      (b"ic09",512),(b"ic10",1024),(b"ic11",32),(b"ic12",64),(b"ic13",256),(b"ic14",512)]:
        stream = io.BytesIO()
        frames[size].save(stream, format="PNG")
        payload = stream.getvalue()
        chunks.append(struct.pack(">4sI", kind, len(payload)+8) + payload)
    data = b"".join(chunks)
    (ICONS / "Zyl.icns").write_bytes(struct.pack(">4sI", b"icns", len(data)+8) + data)


if __name__ == "__main__":
    main()
