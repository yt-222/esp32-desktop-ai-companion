"""Generate the 16x16 GB2312 / 8x16 ASCII bitmaps used by main/display.c.

Run from the project root with any Python that has Pillow:
    python _work/tools/gen_oled_font.py

It writes main/assets/{cjk_idx.bin,cjk_glyph.bin,ascii.bin}. Glyphs are rendered
from Noto Sans SC (CJK) and a monospace OFL font (ASCII) and thresholded, so the
panel gets crisp 1-bit pixels instead of grey antialiasing.

Both fonts must be redistributable: Noto Sans SC is SIL OFL 1.1, Cascadia Mono
is SIL OFL 1.1 (see licenses/OFL-1.1.txt and THIRD_PARTY_NOTICES.md).

Layout expected by display.c:
  ascii.bin     95 glyphs x 16 bytes (codepoints 32..126), 1 byte per row, MSB left
  cjk_idx.bin   uint16 little-endian codepoints, ascending
  cjk_glyph.bin 32 bytes per glyph (16 rows x 2 bytes, high byte = left 8 px)
"""

import os
import pathlib

from PIL import Image, ImageDraw, ImageFont

ROOT = pathlib.Path(__file__).resolve().parents[2]
OUT = ROOT / "main" / "assets"

# Override with COMPANION_CJK_FONT / COMPANION_ASCII_FONT if the fonts live elsewhere.
CJK_FONT_PATH = os.environ.get(
    "COMPANION_CJK_FONT", r"C:\Windows\Fonts\NotoSansSC-VF.ttf"
)
ASCII_FONT_PATH = os.environ.get(
    "COMPANION_ASCII_FONT", r"C:\Windows\Fonts\CascadiaMono.ttf"
)

THRESHOLD = int(os.environ.get("COMPANION_FONT_THRESHOLD", "64"))


def _load_cjk(size):
    """Load the CJK font at *size*, optionally picking a named variation axis."""
    font = ImageFont.truetype(CJK_FONT_PATH, size)
    weight = os.environ.get("COMPANION_CJK_WEIGHT", "")
    if weight:
        try:
            font.set_variation_by_name(weight)
        except Exception as exc:  # not a variable font, or unknown instance
            print(f"warning: cannot select weight {weight!r}: {exc}")
    return font


def _fit_cjk(size_hint=16):
    """Largest size whose CJK ink box fits 16x16, rendered with ink centering."""
    forced = int(os.environ.get("COMPANION_CJK_SIZE", "0"))
    sizes = [forced] if forced else list(range(size_hint, 10, -1))
    for size in sizes:
        font = _load_cjk(size)
        l, t, r, b = font.getbbox("国")
        if (r - l) <= 16 and (b - t) <= 16:
            return font, size
    raise RuntimeError("no usable CJK size")


def _fit_ascii(width=8, height=16):
    """Largest monospace size whose advance fits 8 px and ink fits 16 px tall.

    Baseline is chosen once for the whole set, so all glyphs line up; the limit is
    the tallest ink above and below that baseline, not the font's line box.
    """
    for size in range(16, 8, -1):
        font = ImageFont.truetype(ASCII_FONT_PATH, size)
        advance = max(font.getlength(chr(c)) for c in range(32, 127))
        if advance > width:
            continue
        tops, bottoms = [], []
        for c in range(32, 127):
            _, t, _, b = font.getbbox(chr(c))
            tops.append(t)
            bottoms.append(b)
        top, bottom = min(tops), max(bottoms)
        if bottom - top <= height:
            return font, size
    raise RuntimeError("no usable ASCII size")


CJK_FONT, CJK_SIZE = _fit_cjk()
ASCII_FONT, ASCII_SIZE = _fit_ascii()
ASCII_TOP, ASCII_BOTTOM = 0, 0


def _ascii_baseline():
    """Common draw offset so the ASCII ink box sits inside the 16 px cell."""
    tops, bottoms = [], []
    for c in range(32, 127):
        _, t, _, b = ASCII_FONT.getbbox(chr(c))
        tops.append(t)
        bottoms.append(b)
    top, bottom = min(tops), max(bottoms)
    return (16 - (bottom - top)) // 2 - top


def _cjk_offset():
    """Fixed draw offset from a reference glyph, so every CJK row keeps one baseline."""
    l, t, r, b = CJK_FONT.getbbox("国")
    return (16 - (r - l)) // 2 - l, (16 - (b - t)) // 2 - t


CJK_DX, CJK_DY = _cjk_offset()
ASCII_DY = _ascii_baseline()


def glyph_cjk(ch):
    """Render one character into a 16x16 cell using the shared CJK baseline."""
    img = Image.new("L", (16, 16), 0)
    ImageDraw.Draw(img).text((CJK_DX, CJK_DY), ch, font=CJK_FONT, fill=255)
    px = img.load()
    out = bytearray()
    for y in range(16):
        hi = lo = 0
        for x in range(16):
            if px[x, y] > THRESHOLD:
                if x < 8:
                    hi |= 1 << (7 - x)
                else:
                    lo |= 1 << (15 - x)
        out += bytes((hi, lo))
    return bytes(out)


def glyph_ascii(ch):
    """Render one character into an 8x16 cell on the shared ASCII baseline."""
    advance = ASCII_FONT.getlength(ch)
    img = Image.new("L", (16, 16), 0)
    ImageDraw.Draw(img).text(
        ((8 - advance) / 2, ASCII_DY),
        ch,
        font=ASCII_FONT,
        fill=255,
    )
    px = img.load()
    out = bytearray()
    for y in range(16):
        bits = 0
        for x in range(8):
            if px[x, y] > THRESHOLD:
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
    print(
        f"cjk glyphs={len(chars)} bytes={len(blob)} "
        f"ascii=95x16 cjk_size={CJK_SIZE} ascii_size={ASCII_SIZE}"
    )


if __name__ == "__main__":
    main()
