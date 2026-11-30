# Third-party notices

This repository is licensed under the MIT License (see `LICENSE`). It also
contains or derives from the following third-party works, which keep their own
licenses.

## Fonts used to rasterise the OLED bitmaps

`main/assets/cjk_glyph.bin`, `main/assets/cjk_idx.bin` and `main/assets/ascii.bin`
are 1-bit bitmap atlases generated offline by `_work/tools/gen_oled_font.py`.
No font binaries are redistributed in this repository; only the rasterised
glyphs are, together with the notices below as required by the SIL Open Font
License 1.1 (`licenses/OFL-1.1.txt`).

| Font | Used for | Copyright | License |
| --- | --- | --- | --- |
| Noto Sans SC | CJK glyphs (GB2312, 16x16) | Copyright 2014-2021 Adobe (http://www.adobe.com/), with Reserved Font Name 'Source'. Noto is a trademark of Google Inc. | SIL OFL 1.1 |
| Cascadia Mono | ASCII glyphs (8x16) | Copyright (c) 2019 Microsoft Corporation. | SIL OFL 1.1 |

Regeneration is reproducible:

```
set COMPANION_CJK_FONT=C:\Windows\Fonts\NotoSansSC-VF.ttf
set COMPANION_ASCII_FONT=C:\Windows\Fonts\CascadiaMono.ttf
set COMPANION_CJK_WEIGHT=Medium
python _work/tools/gen_oled_font.py
```

## Source components

| Component | Location | Copyright | License |
| --- | --- | --- | --- |
| esp_websocket_client 1.8.0 | `components/esp_websocket_client/` | Copyright 2015-2026 Espressif Systems (Shanghai) CO LTD | Apache License 2.0 (`components/esp_websocket_client/LICENSE`) |
| ESP-IDF 5.2.3 (linked, not vendored) | toolchain | Copyright 2015-2024 Espressif Systems (Shanghai) CO LTD | Apache License 2.0 |
| tiny cJSON (bundled with ESP-IDF `json` component) | toolchain | Copyright (c) 2009-2017 Dave Gamble and cJSON contributors | MIT |

## Notes

- The firmware does not embed any font file, only the generated bitmaps.
- `main/assets/*.bin` are build inputs tracked in git so that builds do not need
  the original fonts; regenerating them requires the fonts listed above.
