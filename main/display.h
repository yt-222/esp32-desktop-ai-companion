/* 1.3 inch 128x64 I2C OLED (SH1106/CH1116, address 0x3C) status display.
 *
 * Primary use is the face renderer in face.c; the text API below is kept for
 * debugging (serial-style messages) but is no longer used by main.c.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Bring up I2C (SDA=GPIO8, SCL=GPIO9) and the panel. Returns false when the
 * panel does not answer after a few retries; every other call then becomes a
 * no-op until the watchdog below finds it. */
bool display_init(void);

/* Start the recovery task: re-probes the panel every 2 s while it is missing
 * (slow supply ramp, carrier board contact) and re-initialises it after a
 * burst of I2C write errors (brown-out). Call once after display_init(),
 * whether or not it succeeded. */
void display_watchdog_start(void);

bool display_present(void);

/* Text API (debug only): four 16 pixel lines, GB2312 glyphs from assets. */
void display_set_line(int line, const char *utf8);
void display_present_lines(void);

/* Push the frame buffer to the panel; only changed pages are transferred. */
void display_flush(void);
void display_clear(void);

/* Drawing primitives for the face renderer. */
void display_pixel(int x, int y, bool on);
void display_fill_rect(int x, int y, int w, int h, bool on);
void display_hline(int x, int y, int w, bool on);
void display_vline(int x, int y, int h, bool on);
void display_line(int x0, int y0, int x1, int y1, bool on);
void display_ellipse(int cx, int cy, int rx, int ry, bool filled, bool on);
void display_char(int x, int y, char c);
