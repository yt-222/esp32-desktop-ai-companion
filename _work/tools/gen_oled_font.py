"""Generate the 16x16 GB2312 / 8x16 ASCII bitmaps used by main/display.c.

Run from the project root with any Python that has Pillow:
    python _work/tools/gen_oled_font.py

It writes main/assets/{cjk_idx.bin,cjk_glyph.bin,ascii.bin}. Glyphs are rendered
from SimHei / Consolas at 16 px and thresholded at 96/255, so the panel gets
crisp 1-bit pixels instead of grey antialiasing.

Layout expected by display.c:
  ascii.bin     95 glyphs x 16 bytes (codepoints 32..126), 1 byte per row, MSB left
  cjk_idx.bin   uint16 little-endian codepoints, ascending
  cjk_glyph.bin 32 bytes per glyph (16 rows x 2 bytes, high byte = left 8 px)
"""

import pathlib

from PIL import Image, ImageDraw, ImageFont

ROOT = pathlib.Path(__file__).resolve().parents[2]
OUT = ROOT / "main" / "assets"

CJK_FONT = ImageFont.truetype(r"C:\Windows\Fonts\simhei.ttf", 16)
ASCII_FONT = ImageFont.truetype(r"C:\Windows\Fonts\consola.ttf", 15)


def glyph_cjk(ch):
    img = Image.new("L", (16, 16), 0)
    ImageDraw.Draw(img).text((0, -1), ch, font=CJK_FONT, fill=255)
    px = img.load()
    out = bytearray()
    for y in range(16):
        hi = lo = 0
        for x in range(16):
            if px[x, y] > 96:
                if x < 8:
                    hi |= 1 << (7 - x)
                else:
                    lo |= 1 << (15 - x)
        out += bytes((hi, lo))
    return bytes(out)


def glyph_ascii(ch):
    img = Image.new("L", (16, 16), 0)
    ImageDraw.Draw(img).text((1, 0), ch, font=ASCII_FONT, fill=255)
    px = img.load()
    out = bytearray()
    for y in range(16):
        bits = 0
        for x in range(8):
            if px[x, y] > 96:
                bits |= 1 << (7 - x)
        out.append(bits)
    return bytes(out)


def main():
    OUT.mkdir(parents=True, exist_ok=True)

    chars, seen = [], set()
    for hi in range(0xA1, 0xF8):
        for lo in range(0xA1, 0xFF):
            try:
                ch = bytes((hi, lo)).decode("gb2312")
            except Exception:
                continue
            if ch not in seen:
                seen.add(ch)
                chars.append(ch)
    chars.sort(key=ord)

    blob = bytearray()
    for ch in chars:
        blob += glyph_cjk(ch)
    (OUT / "cjk_idx.bin").write_bytes(
        b"".join(ord(ch).to_bytes(2, "little") for ch in chars)
    )
    (OUT / "cjk_glyph.bin").write_bytes(bytes(blob))
    (OUT / "ascii.bin").write_bytes(
        b"".join(glyph_ascii(chr(c)) for c in range(32, 127))
    )
    print(f"cjk glyphs={len(chars)} bytes={len(blob)} ascii=95x16")


if __name__ == "__main__":
    main()
