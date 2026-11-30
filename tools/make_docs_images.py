"""Generate docs/images/wiring.png and docs/images/state-machine.png.

Pure Pillow drawing so the diagrams stay reproducible and copyright-clean.
Usage: python tools/make_docs_images.py
"""
import os

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "images")
FONT_CJK = os.environ.get("COMPANION_CJK_FONT", r"C:\Windows\Fonts\NotoSansSC-VF.ttf")

BG = (255, 255, 255)
INK = (32, 38, 48)
MUTED = (110, 120, 135)
LINE = (150, 160, 175)
ACCENT = (37, 99, 235)
WARM = (234, 120, 40)
GREEN = (22, 150, 90)
PANEL = (246, 248, 251)


def font(size, bold=False):
    f = ImageFont.truetype(FONT_CJK, size)
    if bold:
        try:
            f.set_variation_by_name("Bold")
        except Exception:
            pass
    return f


def box(d, x, y, w, h, title, lines, color=INK, fill=BG):
    d.rounded_rectangle([x, y, x + w, y + h], radius=14, fill=fill, outline=color, width=3)
    d.text((x + w // 2, y + 26), title, font=font(30, True), fill=color, anchor="ma")
    yy = y + 66
    for text in lines:
        d.text((x + w // 2, yy), text, font=font(22), fill=MUTED, anchor="ma")
        yy += 32


def arrow(d, pts, label=None, color=LINE, lx=0, ly=0):
    d.line(pts, fill=color, width=3, joint="curve")
    (x1, y1), (x2, y2) = pts[-2], pts[-1]
    import math

    ang = math.atan2(y2 - y1, x2 - x1)
    for delta in (0.45, -0.45):
        d.line(
            [(x2, y2), (x2 - 16 * math.cos(ang - delta), y2 - 16 * math.sin(ang - delta))],
            fill=color,
            width=3,
        )
    if label:
        d.text((lx, ly), label, font=font(20), fill=color, anchor="mm")


def wiring():
    W, H = 1560, 1080
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    d.text((W // 2, 34), "小诺 · 硬件接线总览（ESP32-S3-N16RA8）", font=font(40, True), fill=INK, anchor="ma")

    # central board
    box(d, 590, 380, 380, 300, "ESP32-S3", ["16 MB flash / 8 MB PSRAM", "I2S0 采集 · I2S1 播放", "Wi-Fi 2.4 GHz"], color=ACCENT, fill=PANEL)

    # left column
    box(d, 60, 120, 330, 190, "INMP441 麦克风", ["SCK=GPIO4  WS=GPIO5", "SD=GPIO6  L/R=GND"])
    box(d, 60, 400, 330, 190, "ASRPRO 5.04M", ["唤醒词“小诺同学”", "UART 115200 8N1"])
    box(d, 60, 700, 330, 190, "SH1106 OLED 1.3\"", ["SDA=GPIO8  SCL=GPIO9", "I2C 0x3C  128x64"])

    # right column
    box(d, 1170, 120, 330, 190, "MAX98357A 功放", ["BCLK=GPIO15  LRCK=GPIO16", "DIN=GPIO17  SD→3V3"])
    box(d, 1170, 400, 330, 190, "4Ω/3W 喇叭", ["独立 5V ≥1 A 供电", "470µF + 0.1µF 去耦"])
    box(d, 1170, 700, 330, 190, "WS2812B ×3", ["DIN=GPIO18（必须 DIN）", "+5V / GND"])

    # bottom
    box(d, 590, 790, 380, 190, "SG90 舵机 ×2", ["水平 GPIO10 · 点头 GPIO11", "LEDC 50 Hz / 14 bit"])

    # wires
    arrow(d, [(390, 215), (520, 215), (520, 440), (590, 440)], "I2S0 16 kHz", lx=470, ly=300)
    arrow(d, [(390, 495), (540, 495), (540, 520), (590, 520)], "UART / WAKE", lx=470, ly=470)
    arrow(d, [(590, 560), (520, 560), (520, 795), (390, 795)], "I2C", lx=470, ly=690)
    arrow(d, [(970, 440), (1040, 440), (1040, 215), (1170, 215)], "I2S1", lx=1060, ly=300)
    arrow(d, [(1335, 310), (1335, 345), (1335, 400)], None)
    arrow(d, [(970, 560), (1040, 560), (1040, 795), (1170, 795)], "RMT", lx=1060, ly=690)
    arrow(d, [(780, 680), (780, 790)], "LEDC", lx=830, ly=735)

    d.text(
        (W // 2, 1030),
        "共地是前提；功放必须独立 5V，灯带/舵机建议单独 5V 供电以避免音频底噪",
        font=font(22),
        fill=MUTED,
        anchor="ma",
    )
    img.save(os.path.join(OUT, "wiring.png"), optimize=True)
    print("wrote docs/images/wiring.png")


def state_machine():
    W, H = 1560, 620
    img = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(img)
    d.text((W // 2, 34), "小诺 · 会话状态机（语音 + 表情联动）", font=font(40, True), fill=INK, anchor="ma")

    states = [
        ("待机", "待机", "麦克风关闭\n暖橙呼吸", MUTED),
        ("在听", "在听", "绿呼吸 + 轻微摆动", GREEN),
        ("思考中", "思考中", "蓝色彗星", ACCENT),
        ("说话", "说话", "暖白随音量 + 点头", WARM),
        ("保持安静", "保持安静", "暗红 / 闭麦", (170, 60, 60)),
    ]
    w, h, y = 250, 150, 300
    xs = [70, 380, 690, 1000, 1310]
    for (title, _k, desc, color), x in zip(states, xs):
        box(d, x, y, w, h, title, desc.split("\n"), color=color, fill=PANEL)

    labels = ["唤醒词", "起声", "应答", "保持安静"]
    for i in range(4):
        x1 = xs[i] + w
        x2 = xs[i + 1]
        arrow(d, [(x1 + 6, y + h // 2), (x2 - 6, y + h // 2)], None, color=LINE)
        d.text(((x1 + x2) // 2, y - 26), labels[i], font=font(19), fill=MUTED, anchor="mm")

    # idle timeout loop: 在听 -> 待机
    listen_cx = xs[1] + w // 2
    idle_cx = xs[0] + w // 2
    arrow(d, [(listen_cx, y + h), (listen_cx, y + h + 120), (idle_cx, y + h + 120), (idle_cx, y + h)], None, color=LINE)
    d.text(((listen_cx + idle_cx) // 2, y + h + 100), "30 s 无语音 → 关麦", font=font(20), fill=MUTED, anchor="mm")
    d.text((W // 2, 566), "唤醒后 350 ms 开录；播完 1.2 s 内不重新开录；“保持安静”后 3 s 内的唤醒帧被丢弃", font=font(22), fill=MUTED, anchor="ma")
    img.save(os.path.join(OUT, "state-machine.png"), optimize=True)
    print("wrote docs/images/state-machine.png")


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    wiring()
    state_machine()
