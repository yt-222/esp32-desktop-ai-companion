/* Cute robot face on the 128x64 OLED.
 *
 * Design follows the 16-state reference sheet the user supplied: a rounded
 * head outline, two big solid eyes with a dark highlight, a tiny mouth and
 * small props (?, Z, sparkles, blush, lightning bolt, tear). Everything is
 * drawn procedurally against the primitives in display.c, so it stays crisp on
 * a 1-bit panel.
 *
 * One call per state keeps the face in sync with the LED ring and the servos.
 */

#include "face.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "face";

#define FACE_FPS 25
#define FACE_FRAME_MS (1000 / FACE_FPS)

/* Head outline: x0, y0, x1, y1, corner radius */
#define HEAD_X0 5
#define HEAD_Y0 3
#define HEAD_X1 122
#define HEAD_Y1 60
#define HEAD_R 13

#define EYE_L_X 47
#define EYE_R_X 81
#define EYE_Y 27
#define EYE_RX 9
#define EYE_RY 11

#define MOUTH_Y 47

typedef enum {
    FACE_IDLE,
    FACE_HAPPY,
    FACE_THINK,
    FACE_SPEAK,
    FACE_LISTEN,
    FACE_QUIET,
    FACE_SLEEP,
    FACE_ASK,
    FACE_SURPRISE,
    FACE_ANGRY,
    FACE_SAD,
    FACE_SHY,
    FACE_SLEEPY,
    FACE_CHARGE,
    FACE_ERROR,
    FACE_THANKS,
} face_mode_t;

static volatile face_mode_t s_mode = FACE_IDLE;
static volatile int s_audio_level;
static volatile int s_shake_until_ms;
static volatile face_mode_t s_express_mode;
static volatile int64_t s_express_until_us;
static volatile int64_t s_blink_until_us; /* transition blink: hides a hard cut */

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* ------------------------------------------------------------- primitives */

static void head_outline(void)
{
    const int x0 = HEAD_X0, y0 = HEAD_Y0, x1 = HEAD_X1, y1 = HEAD_Y1;
    for (int off = 0; off < 2; ++off) {
        const int a = x0 + off, b = y0 + off, c = x1 - off, d = y1 - off;
        const int r = HEAD_R - off;
        display_hline(a + r, b, c - a - 2 * r + 1, true);
        display_hline(a + r, d, c - a - 2 * r + 1, true);
        display_vline(a, b + r, d - b - 2 * r + 1, true);
        display_vline(c, b + r, d - b - 2 * r + 1, true);
        const int corners[4][3] = {
            {a + r, b + r, 0}, {c - r, b + r, 1}, {a + r, d - r, 2}, {c - r, d - r, 3}};
        for (int i = 0; i < 4; ++i) {
            const int cx = corners[i][0], cy = corners[i][1], q = corners[i][2];
            const int sx = (q == 0 || q == 2) ? -1 : 1;
            const int sy = (q < 2) ? -1 : 1;
            for (int ang = 0; ang <= 90; ang += 3) {
                const float rad = (float)ang * 3.14159265f / 180.0f;
                const int px = cx + (int)(sx * r * cosf(rad) + (sx > 0 ? 0.5f : -0.5f));
                const int py = cy + (int)(sy * r * sinf(rad) + (sy > 0 ? 0.5f : -0.5f));
                display_pixel(px, py, true);
            }
        }
    }
}

/* The dark dot is the pupil: it drifts to a new spot every 1-3 s so the robot
 * never looks frozen, and each state adds a small bias on top. */
static int s_gaze_x, s_gaze_y;
static int s_gaze_tx, s_gaze_ty;
static int64_t s_gaze_next_ms;

static void gaze_tick(int64_t ms)
{
    if (ms >= s_gaze_next_ms) {
        s_gaze_next_ms = ms + 900 + (int)(esp_random() % 1700u);
        s_gaze_tx = (int)(esp_random() % 11u) - 5;
        s_gaze_ty = (int)(esp_random() % 11u) - 5;
    }
    if (s_gaze_x < s_gaze_tx) {
        s_gaze_x++;
    } else if (s_gaze_x > s_gaze_tx) {
        s_gaze_x--;
    }
    if (s_gaze_y < s_gaze_ty) {
        s_gaze_y++;
    } else if (s_gaze_y > s_gaze_ty) {
        s_gaze_y--;
    }
}

static void eye_open(int cx, int cy, int rx, int ry, int bias_x, int bias_y)
{
    display_ellipse(cx, cy, rx, ry, true, true);

    int gx = s_gaze_x + bias_x;
    int gy = s_gaze_y + bias_y;
    if (gx < 3 - rx) {
        gx = 3 - rx;
    } else if (gx > rx - 3) {
        gx = rx - 3;
    }
    if (gy < 3 - ry) {
        gy = 3 - ry;
    } else if (gy > ry - 4) {
        gy = ry - 4;
    }
    display_ellipse(cx + gx, cy + gy, 2, 2, true, false);
}

static void eye_closed(int cx, int cy, int w, bool smile)
{
    if (smile) {
        display_line(cx - w, cy + 2, cx - w / 2, cy - 2, true);
        display_line(cx - w / 2, cy - 2, cx + w / 2, cy - 2, true);
        display_line(cx + w / 2, cy - 2, cx + w, cy + 2, true);
    } else {
        display_line(cx - w, cy, cx, cy + 2, true);
        display_line(cx, cy + 2, cx + w, cy, true);
    }
}

static void eye_happy(int cx, int cy, int w)
{
    for (int yy = 0; yy < 2; ++yy) {
        display_line(cx - w, cy + 3 + yy, cx, cy - 3 + yy, true);
        display_line(cx, cy - 3 + yy, cx + w, cy + 3 + yy, true);
    }
}

static void eye_half(int cx, int cy)
{
    display_ellipse(cx, cy + 3, EYE_RX, EYE_RY - 4, true, true);
    display_fill_rect(cx - EYE_RX, cy - 8, 2 * EYE_RX + 1, 6, false);
}

static void eye_x(int cx, int cy, int w)
{
    display_line(cx - w, cy - w, cx + w, cy + w, true);
    display_line(cx + w, cy - w, cx - w, cy + w, true);
}

static void eye_angry(int cx, int cy, int w, bool left)
{
    const int s = left ? 1 : -1;
    display_ellipse(cx, cy + 2, EYE_RX - 1, EYE_RY - 3, true, true);
    display_line(cx - w * s, cy - 7, cx + w * s, cy, true);
    display_fill_rect(cx - EYE_RX - 1, cy - 9, 2 * EYE_RX + 3, 4, false);
}

static void eye_sad(int cx, int cy, bool left)
{
    const int s = left ? 1 : -1;
    display_ellipse(cx, cy + 2, EYE_RX - 1, EYE_RY - 2, true, true);
    display_line(cx - 8 * s, cy - 4, cx + 6 * s, cy - 8, true);
}

/* ---------------------------------------------------------------- mouths */

static void mouth_smile(int w, int depth)
{
    for (int x = -w; x <= w; ++x) {
        const int y = MOUTH_Y + 3 - (depth * x * x) / (w * w);
        display_pixel(64 + x, y, true);
        display_pixel(64 + x, y + 1, true);
    }
}

static void mouth_small(int w)
{
    for (int x = -w; x <= w; ++x) {
        display_pixel(64 + x, MOUTH_Y + 2 - (2 * x * x) / (w * w), true);
    }
}

static void mouth_frown(int w)
{
    for (int x = -w; x <= w; ++x) {
        const int y = MOUTH_Y + 4 + (3 * x * x) / (w * w);
        display_pixel(64 + x, y, true);
        display_pixel(64 + x, y + 1, true);
    }
}

static void mouth_flat(int w)
{
    display_hline(64 - w, MOUTH_Y + 2, 2 * w + 1, true);
}

static void mouth_oval(int r)
{
    display_ellipse(64, MOUTH_Y + 2, r, r + 1, true, true);
    display_ellipse(64, MOUTH_Y + 1, r - 2 > 0 ? r - 2 : 1, r - 1, false, false);
}

static void mouth_open(int level)
{
    int h = 2 + level / 2600;
    if (h < 2) {
        h = 2;
    }
    if (h > 9) {
        h = 9;
    }
    display_ellipse(64, MOUTH_Y + 2, 8, h, true, true);
    display_ellipse(64, MOUTH_Y + 2, 4, h - 3 > 0 ? h - 3 : 1, false, false);
}

/* ----------------------------------------------------------------- props */

static void blush(void)
{
    for (int k = 0; k < 4; ++k) {
        display_pixel(27 + k, 43, true);
        display_pixel(27 + k, 45, true);
        display_pixel(87 + k, 43, true);
        display_pixel(87 + k, 45, true);
    }
}

static void sparkles(bool on)
{
    if (!on) {
        return;
    }
    const int pts[3][3] = {{20, 14, 3}, {108, 12, 3}, {104, 48, 2}};
    for (int i = 0; i < 3; ++i) {
        const int x = pts[i][0], y = pts[i][1], r = pts[i][2];
        display_line(x - r, y, x + r, y, true);
        display_line(x, y - r, x, y + r, true);
    }
}

static void question_mark(void)
{
    const int pts[][2] = {{106, 8}, {107, 8}, {108, 8}, {109, 9}, {110, 10},
                          {110, 11}, {109, 12}, {108, 12}, {108, 14}};
    for (unsigned i = 0; i < sizeof(pts) / sizeof(pts[0]); ++i) {
        display_pixel(pts[i][0], pts[i][1], true);
    }
}

static void sleep_z(int64_t t)
{
    const int pos[3][2] = {{98, 20}, {104, 13}, {110, 6}};
    for (int i = 0; i < 3; ++i) {
        if ((t / 500 + i) % 3 == 2) {
            continue;
        }
        const int x = pos[i][0], y = pos[i][1];
        display_line(x, y, x + 4, y, true);
        display_line(x + 4, y, x, y + 4, true);
        display_line(x, y + 4, x + 4, y + 4, true);
    }
}

static void bolt(void)
{
    const int pts[4][2] = {{104, 8}, {98, 20}, {104, 20}, {98, 32}};
    for (int i = 0; i < 3; ++i) {
        display_line(pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1], true);
    }
}

static void tear(int x, int y)
{
    display_ellipse(x, y, 2, 3, true, true);
    display_pixel(x, y + 3, true);
}

/* ---------------------------------------------------------------- render */

static void render(face_mode_t mode, int64_t t, bool blink, int level, int dx)
{
    display_clear();
    head_outline();

    switch (mode) {
    case FACE_HAPPY:
    case FACE_THANKS:
        eye_happy(EYE_L_X + dx, EYE_Y, 8);
        eye_happy(EYE_R_X + dx, EYE_Y, 8);
        mouth_smile(mode == FACE_THANKS ? 7 : 9, mode == FACE_THANKS ? 3 : 4);
        blush();
        sparkles((t / 250) % 2 == 0);
        break;
    case FACE_THINK:
        eye_open(EYE_L_X + dx + 1, EYE_Y - 2, EYE_RX, EYE_RY, 1, -1);
        eye_open(EYE_R_X + dx + 1, EYE_Y - 2, EYE_RX, EYE_RY, 1, -1);
        mouth_flat(6);
        for (int i = 0; i < 3; ++i) {
            if ((int)((t / 300) % 3) >= i) {
                display_fill_rect(56 + i * 7, MOUTH_Y + 6, 3, 3, true);
            }
        }
        break;
    case FACE_SPEAK:
        if (blink) {
            eye_closed(EYE_L_X + dx, EYE_Y, 9, false);
            eye_closed(EYE_R_X + dx, EYE_Y, 9, false);
        } else {
            eye_open(EYE_L_X + dx, EYE_Y, EYE_RX, EYE_RY, 0, 0);
            eye_open(EYE_R_X + dx, EYE_Y, EYE_RX, EYE_RY, 0, 0);
        }
        mouth_open(level);
        break;
    case FACE_LISTEN:
        eye_open(EYE_L_X + dx, EYE_Y, EYE_RX + 2, EYE_RY + 1, 0, -1);
        eye_open(EYE_R_X + dx, EYE_Y, EYE_RX + 2, EYE_RY + 1, 0, -1);
        mouth_small(4);
        for (int s = -1; s <= 1; s += 2) {
            for (int k = 0; k < 4; ++k) {
                display_pixel(64 + s * (40 + k), 24 + k, true);
                display_pixel(64 + s * (40 + k), 30 - k, true);
            }
        }
        break;
    case FACE_QUIET:
        eye_half(EYE_L_X + dx, EYE_Y);
        eye_half(EYE_R_X + dx, EYE_Y);
        mouth_flat(5);
        break;
    case FACE_SLEEPY:
        eye_half(EYE_L_X + dx, EYE_Y);
        eye_half(EYE_R_X + dx, EYE_Y);
        mouth_small(4);
        break;
    case FACE_SLEEP:
        eye_closed(EYE_L_X + dx, EYE_Y, 9, false);
        eye_closed(EYE_R_X + dx, EYE_Y, 9, false);
        mouth_flat(4);
        sleep_z(t);
        break;
    case FACE_ASK:
        eye_open(EYE_L_X + dx, EYE_Y, EYE_RX, EYE_RY, 0, 0);
        eye_open(EYE_R_X + dx, EYE_Y - 1, EYE_RX + 2, EYE_RY + 1, 0, 0);
        mouth_oval(3);
        question_mark();
        break;
    case FACE_SURPRISE:
        eye_open(EYE_L_X + dx, EYE_Y, EYE_RX + 2, EYE_RY + 1, 0, 0);
        eye_open(EYE_R_X + dx, EYE_Y, EYE_RX + 2, EYE_RY + 1, 0, 0);
        mouth_oval(4);
        break;
    case FACE_ANGRY:
        eye_angry(EYE_L_X + dx, EYE_Y, 8, true);
        eye_angry(EYE_R_X + dx, EYE_Y, 8, false);
        mouth_frown(7);
        break;
    case FACE_SAD:
        eye_sad(EYE_L_X + dx, EYE_Y, true);
        eye_sad(EYE_R_X + dx, EYE_Y, false);
        mouth_frown(6);
        tear(66, 42);
        break;
    case FACE_SHY:
        eye_closed(EYE_L_X + dx, EYE_Y, 9, true);
        eye_closed(EYE_R_X + dx, EYE_Y, 9, true);
        mouth_small(4);
        blush();
        break;
    case FACE_CHARGE:
        eye_closed(EYE_L_X + dx, EYE_Y, 9, true);
        eye_closed(EYE_R_X + dx, EYE_Y, 9, true);
        mouth_small(4);
        bolt();
        break;
    case FACE_ERROR:
        eye_x(EYE_L_X + dx, EYE_Y, 7);
        eye_x(EYE_R_X + dx, EYE_Y, 7);
        mouth_flat(5);
        break;
    default: /* FACE_IDLE */
        if (blink) {
            eye_closed(EYE_L_X + dx, EYE_Y, 9, false);
            eye_closed(EYE_R_X + dx, EYE_Y, 9, false);
        } else {
            const int sway = (int)(2.0f * sinf((float)t / 1100.0f));
            eye_open(EYE_L_X + dx, EYE_Y, EYE_RX, EYE_RY, sway, 0);
            eye_open(EYE_R_X + dx, EYE_Y, EYE_RX, EYE_RY, sway, 0);
        }
        mouth_small(4);
        break;
    }
}

static void face_task(void *arg)
{
    (void)arg;
    int64_t next_blink_ms = now_ms() + 2600;
    int64_t blink_until_ms = 0;

    for (;;) {
        const int64_t t = now_ms();
        if (t >= next_blink_ms) {
            blink_until_ms = t + 140;
            next_blink_ms = t + 2400 + (rand() % 2600);
        }
        const bool blink = t < blink_until_ms ||
                           esp_timer_get_time() < s_blink_until_us;

        face_mode_t mode = s_mode;
        if (s_express_until_us != 0 && esp_timer_get_time() < s_express_until_us) {
            mode = s_express_mode;
        }

        int dx = 0;
        if (t < s_shake_until_ms) {
            dx = (int)(3.0f * sinf((float)t / 40.0f));
        }

        gaze_tick(t);
        render(mode, t, blink, s_audio_level, dx);
        display_flush();
        vTaskDelay(pdMS_TO_TICKS(FACE_FRAME_MS));
    }
}

/* ------------------------------------------------------------------- API */

void face_set_state(const char *state)
{
    face_mode_t next = FACE_IDLE;
    if (state != NULL) {
        if (strstr(state, "在听")) {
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
    }
    if (next != s_mode) {
        const char *name = "idle";
        switch (next) {
        case FACE_HAPPY: name = "happy"; break;
        case FACE_THINK: name = "think"; break;
        case FACE_SPEAK: name = "speak"; break;
        case FACE_LISTEN: name = "listen"; break;
        case FACE_QUIET: name = "quiet"; break;
        case FACE_SLEEP: name = "sleep"; break;
        case FACE_ASK: name = "ask"; break;
        case FACE_SURPRISE: name = "surprise"; break;
        case FACE_ANGRY: name = "angry"; break;
        case FACE_SAD: name = "sad"; break;
        case FACE_SHY: name = "shy"; break;
        case FACE_SLEEPY: name = "sleepy"; break;
        case FACE_CHARGE: name = "charge"; break;
        case FACE_ERROR: name = "error"; break;
        case FACE_THANKS: name = "thanks"; break;
        default: break;
        }
        ESP_LOGI(TAG, "face -> %s", name);
        s_mode = next;
        /* a quick blink covers the cut between two very different faces */
        s_blink_until_us = esp_timer_get_time() + 140 * 1000;
    }
    s_express_until_us = 0;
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
    } else if (strstr(name, "感谢")) {
        mode = FACE_THANKS;
    } else if (strstr(name, "询问") || strstr(name, "疑惑")) {
        mode = FACE_ASK;
    } else if (strstr(name, "惊讶")) {
        mode = FACE_SURPRISE;
    } else if (strstr(name, "生气")) {
        mode = FACE_ANGRY;
    } else if (strstr(name, "委屈") || strstr(name, "难过")) {
        mode = FACE_SAD;
    } else if (strstr(name, "害羞")) {
        mode = FACE_SHY;
    } else if (strstr(name, "困")) {
        mode = FACE_SLEEPY;
    } else if (strstr(name, "充电")) {
        mode = FACE_CHARGE;
    } else if (strstr(name, "故障") || strstr(name, "错误")) {
        mode = FACE_ERROR;
    } else {
        return;
    }
    s_express_mode = mode;
    s_express_until_us = esp_timer_get_time() + 1500 * 1000;
    s_blink_until_us = esp_timer_get_time() + 140 * 1000;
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
    s_mode = FACE_IDLE;
    xTaskCreate(face_task, "face", 4096, NULL, 3, NULL);
    ESP_LOGI(TAG, "face renderer started (%d fps)", FACE_FPS);
}
