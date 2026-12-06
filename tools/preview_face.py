"""Offline renderer for the OLED face, mirroring main/face.c.

Design follows the 16-state reference sheet: a rounded head outline, big solid
eyes with a dark highlight, a tiny mouth, and small props (?, Z, sparkles,
blush dashes, lightning, teardrop).

    python tools/preview_face.py [out.png] [state ...]
"""

import math
import pathlib
import sys

from PIL import Image

W, H = 128, 64

# head outline
HEAD = (5, 3, 122, 60, 13)  # x0, y0, x1, y1, corner radius

EYE_L = (47, 27)
EYE_R = (81, 27)
EYE_RX, EYE_RY = 9, 11

MOUTH_Y = 47


class C:
    def __init__(self):
        self.img = Image.new("1", (W, H), 0)

    def px(self, x, y, on=True):
        if 0 <= x < W and 0 <= y < H:
            self.img.putpixel((int(x), int(y)), 1 if on else 0)

    def rect(self, x, y, w, h, on=True):
        for dy in range(h):
            for dx in range(w):
                self.px(x + dx, y + dy, on)

    def line(self, x0, y0, x1, y1, on=True):
        x0, y0, x1, y1 = int(x0), int(y0), int(x1), int(y1)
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
                d = (dx * dx * 100) // (rx * rx) + (dy * dy * 100) // (ry * ry)
                if (d <= 100) if filled else (100 >= d >= 62):
                    self.px(cx + dx, cy + dy, on)


def rounded_head(c):
    x0, y0, x1, y1, r = HEAD
    for off in (0, 1):
        a, b, cc, d = x0 + off, y0 + off, x1 - off, y1 - off
        rr = r - off
        for x in range(a + rr, cc - rr + 1):
            c.px(x, b)
            c.px(x, d)
        for y in range(b + rr, d - rr + 1):
            c.px(a, y)
            c.px(cc, y)
        for cx, cy, sx, sy in ((a + rr, b + rr, -1, -1), (cc - rr, b + rr, 1, -1),
                               (a + rr, d - rr, -1, 1), (cc - rr, d - rr, 1, 1)):
            for ang in range(0, 91, 3):
                rad = math.radians(ang)
                c.px(cx + sx * rr * math.cos(rad), cy + sy * rr * math.sin(rad))


GAZE = (0, 0)  # current pupil offset; render() moves it like gaze_tick() does


def eye_open(c, cx, cy, rx=EYE_RX, ry=EYE_RY, dx=0, dy=0, look=(0, 0)):
    c.ellipse(cx + dx, cy + dy, rx, ry, filled=True)
    # the pupil: a 4x4 dark dot that drifts, clamped inside the eye
    gx = max(3 - rx, min(rx - 3, GAZE[0] + look[0]))
    gy = max(3 - ry, min(ry - 4, GAZE[1] + look[1]))
    c.ellipse(cx + dx + gx, cy + dy + gy, 2, 2, True, False)


def eye_closed(c, cx, cy, w=9, smile=True):
    if smile:
        c.line(cx - w, cy + 2, cx - w // 2, cy - 2)
        c.line(cx - w // 2, cy - 2, cx + w // 2, cy - 2)
        c.line(cx + w // 2, cy - 2, cx + w, cy + 2)
    else:
        c.line(cx - w, cy, cx, cy + 2)
        c.line(cx, cy + 2, cx + w, cy)


def eye_happy(c, cx, cy, w=8):
    for yy in (0, 1):
        c.line(cx - w, cy + 3 + yy, cx, cy - 3 + yy)
        c.line(cx, cy - 3 + yy, cx + w, cy + 3 + yy)


def eye_half(c, cx, cy):
    c.ellipse(cx, cy + 3, EYE_RX, EYE_RY - 4, filled=True)
    c.rect(cx - 9, cy - 8, 19, 6, False)


def eye_wide(c, cx, cy):
    eye_open(c, cx, cy, EYE_RX + 2, EYE_RY + 1)


def eye_x(c, cx, cy, w=7):
    c.line(cx - w, cy - w, cx + w, cy + w)
    c.line(cx + w, cy - w, cx - w, cy + w)


def eye_angry(c, cx, cy, w=8, left=True):
    s = 1 if left else -1
    c.ellipse(cx, cy + 2, EYE_RX - 1, EYE_RY - 3, filled=True)
    c.line(cx - w * s, cy - 7, cx + w * s, cy)       # angry brow cuts the eye
    c.rect(cx - 10, cy - 9, 21, 4, False)


def eye_sad(c, cx, cy, left=True):
    s = 1 if left else -1
    c.ellipse(cx, cy + 2, EYE_RX - 1, EYE_RY - 2, filled=True)
    c.line(cx - 8 * s, cy - 4, cx + 6 * s, cy - 8)   # droopy brow


def mouth_smile(c, w=9, depth=4):
    for x in range(-w, w + 1):
        y = MOUTH_Y + 3 - (depth * x * x) // (w * w)
        c.px(64 + x, y)
        c.px(64 + x, y + 1)


def mouth_small(c, w=4):
    for x in range(-w, w + 1):
        y = MOUTH_Y + 2 - (2 * x * x) // (w * w)
        c.px(64 + x, y)


def mouth_o(c, r=4):
    c.ellipse(64, MOUTH_Y + 2, r, r + 1, filled=True)
    c.ellipse(64, MOUTH_Y + 1, r - 2, r - 1, filled=False)


def mouth_open(c, level):
    h = max(2, min(9, 2 + level // 2600))
    c.ellipse(64, MOUTH_Y + 2, 8, h, filled=True)
    c.ellipse(64, MOUTH_Y + 2, 4, max(1, h - 3), filled=False)


def mouth_flat(c, w=6):
    c.line(64 - w, MOUTH_Y + 2, 64 + w, MOUTH_Y + 2)


def mouth_frown(c, w=7):
    for x in range(-w, w + 1):
        y = MOUTH_Y + 4 + (3 * x * x) // (w * w)
        c.px(64 + x, y)


def blush(c):
    for x in (27, 87):
        for k in range(4):
            c.px(x + k, 43)
            c.px(x + k, 45)


def sparkles(c, on=True):
    if not on:
        return
    for (x, y, r) in ((20, 14, 3), (108, 12, 3), (104, 48, 2)):
        c.line(x - r, y, x + r, y)
        c.line(x, y - r, x, y + r)


def question(c):
    for x, y in ((106, 8), (107, 8), (108, 8), (109, 9), (110, 10), (110, 11),
                 (109, 12), (108, 12), (108, 14)):
        c.px(x, y)


def zzz(c, t):
    for i, (x, y) in enumerate(((98, 20), (104, 13), (110, 6))):
        if (t // 500 + i) % 3 != 2:
            c.line(x, y, x + 4, y)
            c.line(x + 4, y, x, y + 4)
            c.line(x, y + 4, x + 4, y + 4)


def bolt(c):
    pts = [(104, 8), (98, 20), (104, 20), (98, 32)]
    c.line(*pts[0], *pts[1])
    c.line(*pts[1], *pts[2])
    c.line(*pts[2], *pts[3])


def tear(c, x, y):
    c.ellipse(x, y, 2, 3, filled=True)
    c.px(x, y + 3)


def render(state, t=0, level=0, blink=False):
    c = C()
    rounded_head(c)

    if state == "idle":
        if blink:
            eye_closed(c, *EYE_L, smile=False)
            eye_closed(c, *EYE_R, smile=False)
        else:
            eye_open(c, *EYE_L)
            eye_open(c, *EYE_R)
        mouth_small(c)
    elif state == "happy":
        eye_happy(c, *EYE_L)
        eye_happy(c, *EYE_R)
        mouth_smile(c)
        blush(c)
        sparkles(c, (t // 250) % 2 == 0)
    elif state == "think":
        eye_open(c, EYE_L[0] + 1, EYE_L[1] - 2, look=(1, -1))
        eye_open(c, EYE_R[0] + 1, EYE_R[1] - 2, look=(1, -1))
        mouth_flat(c)
        for i in range(3):
            if (t // 300) % 3 >= i:
                c.rect(56 + i * 7, MOUTH_Y + 6, 3, 3)
    elif state == "speak":
        eye_open(c, *EYE_L)
        eye_open(c, *EYE_R)
        mouth_open(c, level)
    elif state == "listen":
        eye_wide(c, *EYE_L)
        eye_wide(c, *EYE_R)
        mouth_small(c)
        for s in (-1, 1):                       # sound arcs at the sides
            for k in range(4):
                c.px(64 + s * (40 + k), 24 + k)
                c.px(64 + s * (40 + k), 30 - k)
    elif state == "ask":
        eye_open(c, *EYE_L)
        eye_wide(c, EYE_R[0], EYE_R[1] - 1)
        mouth_o(c)
        question(c)
    elif state == "surprise":
        eye_wide(c, *EYE_L)
        eye_wide(c, *EYE_R)
        mouth_o(c, 4)
    elif state == "angry":
        eye_angry(c, *EYE_L, left=True)
        eye_angry(c, *EYE_R, left=False)
        mouth_frown(c)
    elif state == "sad":
        eye_sad(c, *EYE_L)
        eye_sad(c, *EYE_R)
        mouth_frown(c, 6)
        tear(c, 66, 42)
    elif state == "shy":
        eye_closed(c, *EYE_L)
        eye_closed(c, *EYE_R)
        mouth_small(c)
        blush(c)
    elif state == "sleepy":
        eye_half(c, *EYE_L)
        eye_half(c, *EYE_R)
        mouth_small(c)
    elif state == "sleep":
        eye_closed(c, *EYE_L, smile=False)
        eye_closed(c, *EYE_R, smile=False)
        mouth_flat(c, 4)
        zzz(c, t)
    elif state == "charge":
        eye_closed(c, *EYE_L)
        eye_closed(c, *EYE_R)
        mouth_small(c)
        bolt(c)
    elif state == "error":
        eye_x(c, *EYE_L)
        eye_x(c, *EYE_R)
        mouth_flat(c, 5)
    elif state == "thanks":
        eye_happy(c, *EYE_L)
        eye_happy(c, *EYE_R)
        mouth_smile(c, 7, 3)
        blush(c)
    return c.img


STATES = ["idle", "happy", "think", "speak", "listen", "ask", "surprise", "angry",
          "sad", "shy", "sleepy", "sleep", "charge", "error", "thanks", "idle"]

if __name__ == "__main__":
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else r"F:\dsh-cache\tmp\face_states.png")
    scale, pad, cols = 4, 8, 4
    rows = (len(STATES) + cols - 1) // cols
    cw, ch = W * scale + pad, H * scale + pad
    sheet = Image.new("RGB", (cols * cw + pad, rows * ch + pad), (18, 18, 22))
    for i, st in enumerate(STATES):
        img = render(st, t=900, level=9000).convert("RGB").resize(
            (W * scale, H * scale), Image.NEAREST)
        sheet.paste(img, (pad + (i % cols) * cw, pad + (i // cols) * ch))
    sheet.save(out)
    print("wrote", out, sheet.size)
