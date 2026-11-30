"""Render main/assets/*.bin into a PNG so the OLED glyphs can be eyeballed.

    python _work/tools/preview_font.py [out.png]

Mirrors display.c: ASCII is 8x16 one byte per row, CJK is 16x16 two bytes per row
(high byte = left half), lookup is a binary search over cjk_idx.bin.
"""

import pathlib
import sys

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
ASSETS = ROOT / "main" / "assets"
OUT = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "_work" / "preview-font.png"

SCALE = 4
LINES = [
    "小诺 在听",
    "192.168.1.100",
    "今天天气怎么样",
    "思考中…",
]


def main():
    ascii_bin = (ASSETS / "ascii.bin").read_bytes()
    idx = (ASSETS / "cjk_idx.bin").read_bytes()
    glyphs = (ASSETS / "cjk_glyph.bin").read_bytes()
    count = len(idx) // 2

    def cjk_offset(cp):
        lo, hi = 0, count - 1
        while lo <= hi:
            mid = (lo + hi) // 2
            v = int.from_bytes(idx[mid * 2 : mid * 2 + 2], "little")
            if v == cp:
                return mid * 32
            if v < cp:
                lo = mid + 1
            else:
                hi = mid - 1
        return None

    img = Image.new("1", (128, 64), 0)
    px = img.load()
    for row, text in enumerate(LINES[:4]):
        x = 0
        for ch in text:
            cp = ord(ch)
            if cp < 128 and x + 8 <= 128:
                off = (cp - 32) * 16
                for y in range(16):
                    bits = ascii_bin[off + y]
                    for b in range(8):
                        if bits & (1 << (7 - b)):
                            px[x + b, row * 16 + y] = 1
                x += 8
            elif x + 16 <= 128:
                off = cjk_offset(cp)
                if off is None:
                    x += 16
                    continue
                for y in range(16):
                    hi = glyphs[off + y * 2]
                    lo = glyphs[off + y * 2 + 1]
                    for b in range(8):
                        if hi & (1 << (7 - b)):
                            px[x + b, row * 16 + y] = 1
                        if lo & (1 << (7 - b)):
                            px[x + 8 + b, row * 16 + y] = 1
                x += 16
    img = img.convert("L").resize((128 * SCALE, 64 * SCALE), Image.NEAREST)
    img.save(OUT)
    print(f"wrote {OUT} ({count} CJK glyphs)")


if __name__ == "__main__":
    main()
