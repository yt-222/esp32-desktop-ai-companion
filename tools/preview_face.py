"""Render the face states offline so the geometry can be checked without flashing.

Mirrors the drawing code in main/face.c (128x64, 1 bit). Output is a PNG strip
with a few states at 4x, plus a 1x version of the natural size.

    python tools/preview_face.py [out.png]
"""

import math
import pathlib
import sys

from PIL import Image

W, H = 128, 64

EYE_L_X, EYE_R_X, EYE_Y = 42, 86, 27
EYE_RX, EYE_RY, PUPIL_R = 17, 19, 8
MOUTH_Y = 54


class Canvas:
    def __init__(self):
        self.img = Image.new("1", (W, H), 0)

    def px(self, x, y, on=True):
        if 0 <= x < W and 0 <= y < H:
            self.img.putpixel((x, y), 1 if on else 0)

    def rect(self, x, y, w, h, on=True):
        for dy in range(h):
            for dx in range(w):
                self.px(x + dx, y + dy, on)

    def line(self, x0, y0, x1, y1, on=True):
        dx, dy = abs(x1 - x0), abs(y1 - y0)
        sx = 1 if x0 < x1 else -1
        sy = 1 if y0 < y1 else -1
        err = dx - dy
        while True:
            self.px(x0, y0, on)
            if x0 == x1 and y0 == y1:
                break
            e2 = 2 * err
            if e2 > -dy:
                err -= dy
                x0 += sx
            if e2 < dx:
                err += dx
                y0 += sy

    def ellipse(self, cx, cy, rx, ry, filled=True, on=True):
        if rx <= 0 or ry <= 0:
            return
        for dy in range(-ry, ry + 1):
            for dx in range(-rx, rx + 1):
                nx = dx * dx * 100 // (rx * rx)
                ny = dy * dy * 100 // (ry * ry)
                d = nx + ny
                if (d <= 100) if filled else (100 >= d >= 78):
                    self.px(cx + dx, cy + dy, on)


def open_eye(c, cx, cy, rx, ry, pdx, pdy, blink=False):
    if blink:
        c.line(cx - rx, cy, cx + rx, cy)
        c.line(cx - rx + 2, cy + 1, cx + rx - 2, cy + 1)
        return
    c.ellipse(cx, cy, rx, ry, filled=False)
    c.ellipse(cx + pdx, cy + pdy, PUPIL_R, PUPIL_R)
    c.px(cx + pdx - 2, cy + pdy - 2, False)


def happy_eye(c, cx, cy, w):
    c.line(cx - w, cy + 5, cx, cy - 5)
    c.line(cx, cy - 5, cx + w, cy + 5)
    c.line(cx - w, cy + 6, cx, cy - 4)
    c.line(cx, cy - 4, cx + w, cy + 6)


def angry_eye(c, cx, cy, w, left):
    s = 1 if left else -1
    c.line(cx - w * s, cy - 7, cx + w * s, cy + 5)
    c.line(cx - w * s, cy - 6, cx + w * s, cy + 6)
    c.line(cx - w * s, cy - 5, cx + w * s, cy + 7)


def x_eye(c, cx, cy, w):
    c.line(cx - w, cy - w, cx + w, cy + w)
    c.line(cx + w, cy - w, cx - w, cy + w)


def closed_eye(c, cx, cy, w):
    c.line(cx - w, cy, cx, cy + 3)
    c.line(cx, cy + 3, cx + w, cy)


def smile(c, cx, cy, w, depth):
    for x in range(-w, w + 1):
        y = cy + depth - (depth * x * x) // (w * w)
        c.px(cx + x, y)
        c.px(cx + x, y + 1)


def frown(c, cx, cy, w, depth):
    for x in range(-w, w + 1):
        y = cy - depth + (depth * x * x) // (w * w)
        c.px(cx + x, y)
        c.px(cx + x, y + 1)


def mouth(c, mode, t, level):
    if mode == "happy":
        smile(c, 64, MOUTH_Y - 3, 15, 6)
    elif mode == "angry":
        frown(c, 64, MOUTH_Y + 4, 12, 5)
    elif mode == "confused":
        c.line(58, MOUTH_Y + 2, 70, MOUTH_Y - 1)
    elif mode in ("sleep", "quiet"):
        c.line(60, MOUTH_Y + 1, 68, MOUTH_Y + 1)
    elif mode == "speak":
        h = min(14, 2 + level // 2200)
        open_h = h if (t // 90) % 2 else h // 2
        c.ellipse(64, MOUTH_Y + 2, 10, max(2, open_h))
    elif mode == "think":
        for i in range(3):
            if (t // 300) % 3 >= i:
                c.ellipse(58 + i * 6, MOUTH_Y + 1, 1, 1)
    else:
        c.line(56, MOUTH_Y + 1, 72, MOUTH_Y + 1)


def sparkle(c, cx, cy, r):
    c.line(cx - r, cy, cx + r, cy)
    c.line(cx, cy - r, cx, cy + r)


def render(mode, t=0, blink=False, level=8000):
    c = Canvas()
    sway = int(6.0 * math.sin(t / 900.0))
    pdx = sway
    if mode == "idle":
        open_eye(c, EYE_L_X, EYE_Y, EYE_RX, EYE_RY, pdx, 0, blink)
        open_eye(c, EYE_R_X, EYE_Y, EYE_RX, EYE_RY, pdx, 0, blink)
    elif mode == "listen":
        open_eye(c, EYE_L_X, EYE_Y, EYE_RX, EYE_RY + 1, pdx, -2, blink)
        open_eye(c, EYE_R_X, EYE_Y, EYE_RX, EYE_RY + 1, pdx, -2, blink)
    elif mode == "think":
        open_eye(c, EYE_L_X, EYE_Y, EYE_RX, EYE_RY, 5, -4, blink)
        open_eye(c, EYE_R_X, EYE_Y, EYE_RX, EYE_RY, 5, -4, blink)
    elif mode == "speak":
        open_eye(c, EYE_L_X, EYE_Y, EYE_RX, EYE_RY, 0, -1, blink)
        open_eye(c, EYE_R_X, EYE_Y, EYE_RX, EYE_RY, 0, -1, blink)
    elif mode == "quiet":
        for cx in (EYE_L_X, EYE_R_X):
            c.line(cx - EYE_RX, EYE_Y + 2, cx + EYE_RX, EYE_Y + 2)
            c.line(cx - EYE_RX, EYE_Y + 3, cx + EYE_RX, EYE_Y + 3)
    elif mode == "sleep":
        closed_eye(c, EYE_L_X, EYE_Y, EYE_RX - 2)
        closed_eye(c, EYE_R_X, EYE_Y, EYE_RX - 2)
    elif mode == "happy":
        happy_eye(c, EYE_L_X, EYE_Y, 12)
        happy_eye(c, EYE_R_X, EYE_Y, 12)
        sparkle(c, 20, 12, 4)
        sparkle(c, 108, 14, 3)
    elif mode == "confused":
        open_eye(c, EYE_L_X, EYE_Y, EYE_RX - 2, EYE_RY - 2, -3, 1)
        open_eye(c, EYE_R_X, EYE_Y, EYE_RX + 1, EYE_RY + 3, 3, 1)
    elif mode == "angry":
        angry_eye(c, EYE_L_X, EYE_Y, 12, True)
        angry_eye(c, EYE_R_X, EYE_Y, 12, False)

    elif mode == "error":
        x_eye(c, EYE_L_X, EYE_Y, 10)
        x_eye(c, EYE_R_X, EYE_Y, 10)
    mouth(c, mode, t, level)
    return c.img


STATES = ["idle", "listen", "think", "speak", "happy", "confused", "angry", "sleep"]

if __name__ == "__main__":
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else r"F:\dsh-cache\tmp\face_states.png")
    scale, pad = 4, 8
    cols = 4
    rows = (len(STATES) + cols - 1) // cols
    cw, ch = W * scale + pad, H * scale + pad
    sheet = Image.new("RGB", (cols * cw + pad, rows * ch + pad), (24, 24, 28))
    for i, st in enumerate(STATES):
        img = render(st, t=800).convert("RGB").resize((W * scale, H * scale), Image.NEAREST)
        x = pad + (i % cols) * cw
        y = pad + (i // cols) * ch
        sheet.paste(img, (x, y))
    sheet.save(out)
    print("wrote", out, sheet.size)
