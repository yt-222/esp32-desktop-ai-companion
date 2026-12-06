"""Render the idle face at nine pupil positions so the gaze range can be checked
before flashing. Run: python tools/preview_gaze.py [out.png]"""

import pathlib
import sys

from PIL import Image

import preview_face as pf

if __name__ == "__main__":
    out = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else r"F:\dsh-cache\tmp\face_gaze.png")
    scale, pad, cols = 4, 8, 3
    cw, ch = pf.W * scale + pad, pf.H * scale + pad
    sheet = Image.new("RGB", (cols * cw + pad, cols * ch + pad), (18, 18, 22))
    i = 0
    for gy in (-5, 0, 5):
        for gx in (-5, 0, 5):
            pf.GAZE = (gx, gy)
            img = pf.render("idle", t=900).convert("RGB").resize(
                (pf.W * scale, pf.H * scale), Image.NEAREST)
            sheet.paste(img, (pad + (i % cols) * cw, pad + (i // cols) * ch))
            i += 1
    pf.GAZE = (0, 0)
    sheet.save(out)
    print("wrote", out, sheet.size)
