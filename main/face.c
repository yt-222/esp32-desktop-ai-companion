/* Facial expressions on the 128x64 OLED.
 *
 * The panel is the robot's face: two eyes plus a mouth, with per-state
 * animation (blink, pupil saccades, speaking mouth driven by the audio level,
 * sleeping "z", sparkles when happy, head shake on errors).
 *
 * Geometry is procedural rather than bitmap based, so it stays crisp on a
 * 1-bit panel and costs almost no flash. States are set with the same Chinese
 * labels main.c already uses for the LED strip and the servos, which keeps the
 * three outputs in sync from one call.
 */

#include "face.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

static const char *TAG = "face";

#define FACE_FPS 25
#define FACE_FRAME_MS (1000 / FACE_FPS)

#define EYE_L_X 42
#define EYE_R_X 86
#define EYE_Y 27
#define EYE_RX 17
#define EYE_RY 19
#define PUPIL_R 8
#define MOUTH_Y 54

typedef enum {
    FACE_BOOT,
    FACE_IDLE,
    FACE_LISTEN,
    FACE_THINK,
    FACE_SPEAK,
    FACE_QUIET,
    FACE_SLEEP,
    FACE_HAPPY,
    FACE_CONFUSED,
    FACE_ANGRY,
    FACE_ERROR,
} face_mode_t;

static volatile face_mode_t s_mode = FACE_BOOT;
static volatile int s_audio_level;      /* 0..32767, peak of the last chunk */
static volatile int s_shake_until_ms;    /* head shake window */
static volatile face_mode_t s_express_mode;
static volatile int64_t s_express_until_us;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* ---------------------------------------------------------------- eyes */

static void draw_open_eye(int cx, int cy, int rx, int ry, int pdx, int pdy,
                          bool blink)
{
    if (blink) {
        display_line(cx - rx, cy, cx + rx, cy, true);
        display_line(cx - rx + 2, cy + 1, cx + rx - 2, cy + 1, true);
        return;
    }
    display_ellipse(cx, cy, rx, ry, false, true);
    display_ellipse(cx + pdx, cy + pdy, PUPIL_R, PUPIL_R, true, true);
    /* catch-light: one dark pixel inside the pupil reads as a highlight */
    display_pixel(cx + pdx - 2, cy + pdy - 2, false);
}

static void draw_happy_eye(int cx, int cy, int w)
{
    display_line(cx - w, cy + 5, cx, cy - 5, true);
    display_line(cx, cy - 5, cx + w, cy + 5, true);
    display_line(cx - w, cy + 6, cx, cy - 4, true);
    display_line(cx, cy - 4, cx + w, cy + 6, true);
}

static void draw_angry_eye(int cx, int cy, int w, bool left)
{
    const int s = left ? 1 : -1;
    display_line(cx - w * s, cy - 7, cx + w * s, cy + 5, true);
    display_line(cx - w * s, cy - 6, cx + w * s, cy + 6, true);
    display_line(cx - w * s, cy - 5, cx + w * s, cy + 7, true);
}

static void draw_x_eye(int cx, int cy, int w)
{
    display_line(cx - w, cy - w, cx + w, cy + w, true);
    display_line(cx + w, cy - w, cx - w, cy + w, true);
}

static void draw_closed_eye(int cx, int cy, int w)
{
    display_line(cx - w, cy, cx, cy + 3, true);
    display_line(cx, cy + 3, cx + w, cy, true);
}

/* ---------------------------------------------------------------- mouth */

static void draw_smile(int cx, int cy, int w, int depth)
{
    for (int x = -w; x <= w; ++x) {
        const int y = cy + depth - (depth * (x * x)) / (w * w);
        display_pixel(cx + x, y, true);
        display_pixel(cx + x, y + 1, true);
    }
}

static void draw_frown(int cx, int cy, int w, int depth)
{
    for (int x = -w; x <= w; ++x) {
        const int y = cy - depth + (depth * (x * x)) / (w * w);
        display_pixel(cx + x, y, true);
        display_pixel(cx + x, y + 1, true);
    }
}

static void draw_mouth(face_mode_t mode, int64_t t)
{
    switch (mode) {
    case FACE_HAPPY:
        draw_smile(64, MOUTH_Y - 3, 15, 6);
        break;
    case FACE_ANGRY:
        draw_frown(64, MOUTH_Y + 4, 12, 5);
        break;
    case FACE_CONFUSED:
        display_line(58, MOUTH_Y + 2, 70, MOUTH_Y - 1, true);
        break;
    case FACE_SLEEP:
        display_line(60, MOUTH_Y + 1, 68, MOUTH_Y + 1, true);
        break;
    case FACE_QUIET:
        display_line(60, MOUTH_Y + 1, 68, MOUTH_Y + 1, true);
        break;
    case FACE_SPEAK: {
        const int level = s_audio_level;
        int h = 2 + level / 2200; /* 2..16 px */
        if (h > 14) {
            h = 14;
        }
        const int open = (t / 90) % 2 ? h : h / 2;
        display_ellipse(64, MOUTH_Y + 2, 10, open < 2 ? 2 : open, true, true);
        break;
    }
    case FACE_THINK:
        for (int i = 0; i < 3; ++i) {
            const int on = ((t / 300) % 3) >= i;
            if (on) {
                display_ellipse(58 + i * 6, MOUTH_Y + 1, 1, 1, true, true);
            }
        }
        break;
    default:
        display_line(56, MOUTH_Y + 1, 72, MOUTH_Y + 1, true);
        break;
    }
}

/* --------------------------------------------------------------- extras */

static void draw_sparkle(int cx, int cy, int r)
{
    display_line(cx - r, cy, cx + r, cy, true);
    display_line(cx, cy - r, cx, cy + r, true);
}

static void draw_sleep_z(int64_t t)
{
    static const int px[3] = {86, 96, 106};
    for (int i = 0; i < 3; ++i) {
        const int phase = (int)((t / 600 + i) % 3);
        const int y = 12 - phase * 6 + (i * 3);
        if (y > -12 && y < 40) {
            display_char(px[i], y, 'z');
        }
    }
}

/* ---------------------------------------------------------------- frame */

static void render(face_mode_t mode, int64_t t, bool blink, int dx)
{
    display_clear();

    if (mode == FACE_BOOT) {
        /* eyes open progressively: a "powering up" beat before the first state */
        const int grow = (int)(t % 1200);
        const int rx = grow > 300 ? EYE_RX : 4 + grow / 25;
        const int ry = grow > 300 ? EYE_RY : 2 + grow / 40;
        draw_open_eye(EYE_L_X + dx, EYE_Y, rx, ry > 18 ? 18 : ry, 0, 0, false);
        draw_open_eye(EYE_R_X + dx, EYE_Y, rx, ry > 18 ? 18 : ry, 0, 0, false);
        display_line(48, MOUTH_Y, 80, MOUTH_Y, true);
        return;
    }

    const int sway = (int)(6.0f * sinf((float)t / 900.0f));
    const int pdx = (mode == FACE_IDLE || mode == FACE_LISTEN) ? sway : 0;
    int pdy = 0;

    switch (mode) {
    case FACE_LISTEN:
        draw_open_eye(EYE_L_X + dx, EYE_Y, EYE_RX, EYE_RY + 1, pdx, -2, blink);
        draw_open_eye(EYE_R_X + dx, EYE_Y, EYE_RX, EYE_RY + 1, pdx, -2, blink);
        break;
    case FACE_THINK:
        pdy = -4;
        draw_open_eye(EYE_L_X + dx, EYE_Y, EYE_RX, EYE_RY, 5, pdy, blink);
        draw_open_eye(EYE_R_X + dx, EYE_Y, EYE_RX, EYE_RY, 5, pdy, blink);
        break;
    case FACE_SPEAK:
        draw_open_eye(EYE_L_X + dx, EYE_Y, EYE_RX, EYE_RY, 0, -1, blink);
        draw_open_eye(EYE_R_X + dx, EYE_Y, EYE_RX, EYE_RY, 0, -1, blink);
        break;
    case FACE_QUIET:
        display_line(EYE_L_X - EYE_RX + dx, EYE_Y + 2, EYE_L_X + EYE_RX + dx,
                     EYE_Y + 2, true);
        display_line(EYE_L_X - EYE_RX + dx, EYE_Y + 3, EYE_L_X + EYE_RX + dx,
                     EYE_Y + 3, true);
        display_line(EYE_R_X - EYE_RX + dx, EYE_Y + 2, EYE_R_X + EYE_RX + dx,
                     EYE_Y + 2, true);
        display_line(EYE_R_X - EYE_RX + dx, EYE_Y + 3, EYE_R_X + EYE_RX + dx,
                     EYE_Y + 3, true);
        break;
    case FACE_SLEEP:
        draw_closed_eye(EYE_L_X + dx, EYE_Y, EYE_RX - 2);
        draw_closed_eye(EYE_R_X + dx, EYE_Y, EYE_RX - 2);
        draw_sleep_z(t);
        break;
    case FACE_HAPPY:
        draw_happy_eye(EYE_L_X + dx, EYE_Y, 12);
        draw_happy_eye(EYE_R_X + dx, EYE_Y, 12);
        if (((t / 250) % 2) == 0) {
            draw_sparkle(20, 12, 4);
            draw_sparkle(108, 14, 3);
        }
        break;
    case FACE_CONFUSED:
        draw_open_eye(EYE_L_X + dx, EYE_Y, EYE_RX - 2, EYE_RY - 2, -3, 1, false);
        draw_open_eye(EYE_R_X + dx, EYE_Y, EYE_RX + 1, EYE_RY + 3, 3, 1, false);
        display_char(111, 4, '?');
        break;
    case FACE_ANGRY:
        draw_angry_eye(EYE_L_X + dx, EYE_Y, 12, true);
        draw_angry_eye(EYE_R_X + dx, EYE_Y, 12, false);
        break;
    case FACE_ERROR:
        draw_x_eye(EYE_L_X + dx, EYE_Y, 10);
        draw_x_eye(EYE_R_X + dx, EYE_Y, 10);
        break;
    default: /* FACE_IDLE */
        draw_open_eye(EYE_L_X + dx, EYE_Y, EYE_RX, EYE_RY, pdx, 0, blink);
        draw_open_eye(EYE_R_X + dx, EYE_Y, EYE_RX, EYE_RY, pdx, 0, blink);
        break;
    }

    draw_mouth(mode, t);
}

static void face_task(void *arg)
{
    (void)arg;
    int64_t next_blink_ms = now_ms() + 2600;
    int64_t blink_until_ms = 0;

    for (;;) {
        const int64_t t = now_ms();

        if (t >= next_blink_ms) {
            blink_until_ms = t + 150;
            next_blink_ms = t + 2400 + (rand() % 2600);
        }
        const bool blink = t < blink_until_ms;

        face_mode_t mode = s_mode;
        if (s_express_until_us != 0 && esp_timer_get_time() < s_express_until_us) {
            mode = s_express_mode;
        }

        int dx = 0;
        if (t < s_shake_until_ms) {
            dx = (int)(3.0f * sinf((float)t / 40.0f));
        }

        render(mode, t, blink, dx);
        display_flush();
        vTaskDelay(pdMS_TO_TICKS(FACE_FRAME_MS));
    }
}

/* ----------------------------------------------------------------- API */

void face_set_state(const char *state)
{
    face_mode_t next = FACE_IDLE;
    if (state == NULL) {
        next = FACE_IDLE;
    } else if (strstr(state, "启动")) {
        next = FACE_BOOT;
    } else if (strstr(state, "在听")) {
        next = FACE_LISTEN;
    } else if (strstr(state, "思考")) {
        next = FACE_THINK;
    } else if (strstr(state, "说话")) {
        next = FACE_SPEAK;
    } else if (strstr(state, "安静")) {
        next = FACE_QUIET;
    } else if (strstr(state, "休眠")) {
        next = FACE_SLEEP;
    }
    if (next != s_mode) {
        ESP_LOGI(TAG, "face -> %s", state ? state : "待机");
        s_mode = next;
    }
    s_express_until_us = 0; /* a real state change beats a transient expression */
}

void face_express(const char *name)
{
    face_mode_t mode;
    if (name == NULL || name[0] == '\0') {
        s_express_until_us = 0;
        return;
    }
    if (strstr(name, "开心")) {
        mode = FACE_HAPPY;
    } else if (strstr(name, "疑惑") || strstr(name, "听不清")) {
        mode = FACE_CONFUSED;
    } else if (strstr(name, "生气") || strstr(name, "不同意")) {
        mode = FACE_ANGRY;
    } else if (strstr(name, "故障") || strstr(name, "错误")) {
        mode = FACE_ERROR;
    } else {
        return;
    }
    s_express_mode = mode;
    s_express_until_us = esp_timer_get_time() + 1500 * 1000;
    ESP_LOGI(TAG, "express %s", name);
}

void face_shake(int ms)
{
    s_shake_until_ms = (int)(now_ms() + ms);
}

void face_note_audio_level(int peak)
{
    s_audio_level = peak;
}

void face_init(void)
{
    /* start on the boot animation; main.c switches to 待机/在听 when ready */
    s_mode = FACE_BOOT;
    xTaskCreate(face_task, "face", 4096, NULL, 3, NULL);
    ESP_LOGI(TAG, "face renderer started (%d fps)", FACE_FPS);
}
