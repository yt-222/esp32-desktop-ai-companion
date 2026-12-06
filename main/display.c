#include "display.h"

#include <string.h>

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "display";

#define OLED_SDA_GPIO 8
#define OLED_SCL_GPIO 9
#define OLED_ADDR 0x3C
#define OLED_WIDTH 128
#define OLED_HEIGHT 64
#define OLED_PAGES (OLED_HEIGHT / 8)

/* Bus recovery knobs. The panel shares its supply with the amplifier and the
 * servos on the carrier board, so its own power-on reset can lag behind the
 * MCU boot: probe a few times, then keep a watchdog looking until it appears. */
#define DISPLAY_PROBE_ATTEMPTS 8
#define DISPLAY_WATCHDOG_MS 2000
#define DISPLAY_ERRORS_BEFORE_REINIT 8

/* Font blobs are linked in by EMBED_FILES (see main/CMakeLists.txt). */
extern const uint8_t _binary_cjk_idx_bin_start[] asm("_binary_cjk_idx_bin_start");
extern const uint8_t _binary_cjk_idx_bin_end[] asm("_binary_cjk_idx_bin_end");
extern const uint8_t _binary_cjk_glyph_bin_start[] asm("_binary_cjk_glyph_bin_start");
extern const uint8_t _binary_ascii_bin_start[] asm("_binary_ascii_bin_start");

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static bool s_present;
static bool s_bus_ready;
static bool s_watchdog_started;
static bool s_flashed;
static uint32_t s_consecutive_write_errors;
static uint8_t s_fb[OLED_PAGES][OLED_WIDTH];
static uint8_t s_shadow[OLED_PAGES][OLED_WIDTH];
static char s_lines[4][40];

static bool panel_init_sequence(void);
static void display_watchdog_task(void *arg);
void display_present_lines(void);

static void put_pixel(int x, int y, int on)
{
    if (x < 0 || x >= OLED_WIDTH || y < 0 || y >= OLED_HEIGHT) {
        return;
    }
    const int page = y / 8;
    const uint8_t bit = (uint8_t)(1u << (y % 8));
    if (on) {
        s_fb[page][x] |= bit;
    } else {
        s_fb[page][x] &= (uint8_t)~bit;
    }
}

static bool i2c_write(const uint8_t *data, size_t length)
{
    if (!s_present) {
        return false;
    }
    if (i2c_master_transmit(s_dev, data, length, 50) == ESP_OK) {
        s_consecutive_write_errors = 0;
        return true;
    }
    ++s_consecutive_write_errors;
    return false;
}

static bool oled_cmds(const uint8_t *cmds, size_t count)
{
    uint8_t buf[32];
    if (count + 1 > sizeof(buf)) {
        return false;
    }
    buf[0] = 0x00; /* Co = 0, D/C = 0: command stream */
    memcpy(buf + 1, cmds, count);
    return i2c_write(buf, count + 1);
}

static uint32_t utf8_next(const char **cursor)
{
    const uint8_t *p = (const uint8_t *)*cursor;
    uint32_t cp;
    int extra;
    if (p[0] < 0x80) {
        cp = p[0];
        extra = 0;
    } else if ((p[0] & 0xE0) == 0xC0) {
        cp = p[0] & 0x1Fu;
        extra = 1;
    } else if ((p[0] & 0xF0) == 0xE0) {
        cp = p[0] & 0x0Fu;
        extra = 2;
    } else if ((p[0] & 0xF8) == 0xF0) {
        cp = p[0] & 0x07u;
        extra = 3;
    } else {
        *cursor += 1;
        return '?';
    }
    for (int i = 1; i <= extra; ++i) {
        if ((p[i] & 0xC0) != 0x80) {
            *cursor += (size_t)i;
            return '?';
        }
        cp = (cp << 6) | (p[i] & 0x3Fu);
    }
    *cursor += (size_t)(extra + 1);
    return cp;
}

static const uint8_t *cjk_glyph(uint32_t cp)
{
    const uint8_t *idx = _binary_cjk_idx_bin_start;
    const size_t count =
        (size_t)(_binary_cjk_idx_bin_end - _binary_cjk_idx_bin_start) / 2;
    size_t lo = 0;
    size_t hi = count;
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        const uint32_t value =
            (uint32_t)idx[mid * 2] | ((uint32_t)idx[mid * 2 + 1] << 8);
        if (value < cp) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < count) {
        const uint32_t value =
            (uint32_t)idx[lo * 2] | ((uint32_t)idx[lo * 2 + 1] << 8);
        if (value == cp) {
            return _binary_cjk_glyph_bin_start + lo * 32;
        }
    }
    return NULL;
}

static int draw_text(int x, int y, const char *utf8, int limit_x)
{
    const char *cursor = utf8;
    while (*cursor != '\0') {
        const uint32_t cp = utf8_next(&cursor);
        if (cp < 32) {
            continue;
        }
        if (cp < 128) {
            if (x + 8 > limit_x) {
                break;
            }
            const uint8_t *glyph = _binary_ascii_bin_start + (cp - 32) * 16;
            for (int row = 0; row < 16; ++row) {
                const uint8_t bits = glyph[row];
                for (int bit = 0; bit < 8; ++bit) {
                    if (bits & (0x80u >> bit)) {
                        put_pixel(x + bit, y + row, 1);
                    }
                }
            }
            x += 8;
        } else {
            if (x + 16 > limit_x) {
                break;
            }
            const uint8_t *glyph = cjk_glyph(cp);
            if (glyph != NULL) {
                for (int row = 0; row < 16; ++row) {
                    const uint8_t hi = glyph[row * 2];
                    const uint8_t lo = glyph[row * 2 + 1];
                    for (int bit = 0; bit < 8; ++bit) {
                        if (hi & (0x80u >> bit)) {
                            put_pixel(x + bit, y + row, 1);
                        }
                        if (lo & (0x80u >> bit)) {
                            put_pixel(x + 8 + bit, y + row, 1);
                        }
                    }
                }
            } else {
                for (int row = 0; row < 16; ++row) {
                    put_pixel(x + 2, y + row, 1);
                    put_pixel(x + 13, y + row, 1);
                    if (row == 0 || row == 15) {
                        for (int bit = 2; bit < 14; ++bit) {
                            put_pixel(x + bit, y + row, 1);
                        }
                    }
                }
            }
            x += 16;
        }
    }
    return x;
}

bool display_present(void)
{
    return s_present;
}

void display_clear(void)
{
    memset(s_fb, 0, sizeof(s_fb));
    for (int i = 0; i < 4; ++i) {
        s_lines[i][0] = '\0';
    }
}

void display_set_line(int line, const char *utf8)
{
    if (line < 0 || line > 3) {
        return;
    }
    const char *text = utf8 != NULL ? utf8 : "";
    if (strncmp(s_lines[line], text, sizeof(s_lines[line]) - 1) == 0) {
        return;
    }
    strncpy(s_lines[line], text, sizeof(s_lines[line]) - 1);
    s_lines[line][sizeof(s_lines[line]) - 1] = '\0';

    for (int row = 0; row < 16; ++row) {
        memset(&s_fb[line * 2 + row / 8][0], 0, OLED_WIDTH);
    }
    draw_text(0, line * 16, s_lines[line], OLED_WIDTH);
}

void display_flush(void)
{
    if (!s_present) {
        return;
    }
    if (memcmp(s_fb, s_shadow, sizeof(s_fb)) == 0) {
        return;
    }
    for (int page = 0; page < OLED_PAGES; ++page) {
        if (memcmp(s_fb[page], s_shadow[page], OLED_WIDTH) == 0) {
            continue; /* animation: only push the pages that actually moved */
        }
        const uint8_t cmds[3] = {(uint8_t)(0xB0 | page), 0x02, 0x10};
        if (!oled_cmds(cmds, sizeof(cmds))) {
            return;
        }
        uint8_t buf[1 + OLED_WIDTH];
        buf[0] = 0x40; /* Co = 0, D/C = 1: data stream */
        memcpy(buf + 1, s_fb[page], OLED_WIDTH);
        if (!i2c_write(buf, sizeof(buf))) {
            return;
        }
        memcpy(s_shadow[page], s_fb[page], OLED_WIDTH);
    }
}

bool display_init(void)
{
    i2c_master_bus_config_t bus_config = {
        .i2c_port = -1,
        .sda_io_num = OLED_SDA_GPIO,
        .scl_io_num = OLED_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    if (i2c_new_master_bus(&bus_config, &s_bus) != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus init failed");
        return false;
    }

    i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = OLED_ADDR,
        /* 400 kHz: the face animation needs ~40 fps. Only the pages that
         * changed are pushed, so a typical frame is 1-4 pages (~3-12 ms).
         * The carrier board has no external pull-ups, so add 4.7k to 3V3 for
         * a solid bus; until then the watchdog + retries below cover the
         * occasional NACK. */
        .scl_speed_hz = 400000,
    };
    if (i2c_master_bus_add_device(s_bus, &dev_config, &s_dev) != ESP_OK) {
        ESP_LOGE(TAG, "I2C device add failed");
        return false;
    }

    s_bus_ready = true;

    /* The panel needs its own power-on reset before it answers on the bus.
     * On a shared 5V/3V3 rail (amplifier inrush, servo current) that can take
     * longer than a single probe, so retry a few times before giving up. */
    for (int attempt = 1; attempt <= DISPLAY_PROBE_ATTEMPTS; ++attempt) {
        s_present = true; /* probe below flips it back off when absent */
        if (i2c_master_probe(s_bus, OLED_ADDR, 50) == ESP_OK) {
            return panel_init_sequence();
        }
        s_present = false;
        if (attempt < DISPLAY_PROBE_ATTEMPTS) {
            ESP_LOGW(TAG, "OLED not answering yet (attempt %d/%d)", attempt,
                     DISPLAY_PROBE_ATTEMPTS);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }

    ESP_LOGW(TAG, "no OLED at 0x%02X on SDA=%d SCL=%d (will keep retrying in "
                  "the background)",
             OLED_ADDR, OLED_SDA_GPIO, OLED_SCL_GPIO);
    return false;
}

void display_watchdog_start(void)
{
    if (s_watchdog_started) {
        return;
    }
    s_watchdog_started = true;
    xTaskCreate(display_watchdog_task, "display_wd", 3072, NULL, 2, NULL);
}

static void display_watchdog_task(void *arg)
{
    (void)arg;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(DISPLAY_WATCHDOG_MS));
        if (!s_bus_ready) {
            continue;
        }
        if (!s_present) {
            if (i2c_master_probe(s_bus, OLED_ADDR, 50) == ESP_OK) {
                ESP_LOGI(TAG, "OLED answered on a later probe; initialising");
                s_present = true;
                if (panel_init_sequence()) {
                    display_present_lines(); /* restore the last text frame */
                }
            }
            continue;
        }
        /* Panel present: a burst of NACKs means it browned out or the wiring
         * moved. Drop it so the branch above can re-initialise it. */
        if (s_consecutive_write_errors >= DISPLAY_ERRORS_BEFORE_REINIT) {
            ESP_LOGW(TAG, "%d consecutive I2C write errors; re-initialising",
                     (int)s_consecutive_write_errors);
            s_present = false;
            s_consecutive_write_errors = 0;
        }
    }
}
/* Redraw the four stored lines after a re-initialisation. */
void display_present_lines(void)
{
    for (int i = 0; i < 4; ++i) {
        display_set_line(i, s_lines[i]);
    }
    memset(s_shadow, 0xFF, sizeof(s_shadow));
    display_flush();
}

static bool panel_init_sequence(void)
{
    /*
     * Panel families differ in how the boost converter is switched on:
     *   - SH1106 / CH1116 : 0xAD,0x8B  (DC-DC on)
     *   - SSD1306         : 0x8D,0x14  (charge pump on)
     * Sending both is safe because each controller ignores the command it does
     * not know, and a panel whose pump stays off shows nothing at all even
     * though every I2C write is acknowledged.
     */
    static const uint8_t init_before_power[] = {
        0xAE,       /* display off */
        0xD5, 0x80, /* clock divide / osc frequency */
        0xA8, 0x3F, /* multiplex ratio 1/64 */
        0xD3, 0x00, /* display offset 0 */
        0x40,       /* start line 0 */
        0x20, 0x02, /* page addressing (SSD1306; ignored elsewhere) */
        0xA1,       /* segment remap */
        0xC8,       /* COM scan direction remapped */
        0xDA, 0x12, /* COM pins alternative */
        0xD9, 0xF1, /* pre-charge period (SH1106 style) */
        0xDB, 0x30, /* VCOM deselect */
        0x81, 0x7F, /* contrast */
    };
    static const uint8_t init_power_on[] = {
        0xAD, 0x8B, /* SH1106/CH1116: DC-DC converter on */
        0x32,       /* CH1116: pump voltage */
        0x8D, 0x14, /* SSD1306: charge pump on */
    };
    static const uint8_t init_after_power[] = {
        0xD9, 0x22, /* CH1116 pre-charge */
        0xDB, 0x40, /* CH1116 VCOM */
        0xA4,       /* display follows RAM */
        0xA6,       /* normal (not inverted) */
        0xAF,       /* display on */
    };
    if (!oled_cmds(init_before_power, sizeof(init_before_power))) {
        ESP_LOGE(TAG, "OLED init (pre-power) failed");
        s_present = false;
        return false;
    }
    if (!oled_cmds(init_power_on, sizeof(init_power_on))) {
        ESP_LOGE(TAG, "OLED init (power) failed");
        s_present = false;
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(100)); /* let the boost converter settle */
    if (!oled_cmds(init_after_power, sizeof(init_after_power))) {
        ESP_LOGE(TAG, "OLED init (display on) failed");
        s_present = false;
        return false;
    }
    ESP_LOGI(TAG, "init sequence written, display should be on now");

    /* Full-white flash: makes "panel is alive but text is invisible" and
     * "panel shows nothing at all" distinguishable at a glance. Only on the
     * first successful init, so a later re-init does not blink the UI. */
    if (!s_flashed) {
        s_flashed = true;
        memset(s_shadow, 0x00, sizeof(s_shadow));
        memset(s_fb, 0xFF, sizeof(s_fb));
        display_flush();
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    display_clear();
    memset(s_shadow, 0xFF, sizeof(s_shadow)); /* force the next flush */
    ESP_LOGI(TAG, "SH1106 128x64 ready on SDA=%d SCL=%d", OLED_SDA_GPIO,
             OLED_SCL_GPIO);
    return true;
}


/* ------------------------------------------------------------------ */
/* Drawing primitives used by the face renderer (face.c).             */
/* ------------------------------------------------------------------ */

void display_pixel(int x, int y, bool on)
{
    put_pixel(x, y, on ? 1 : 0);
}

void display_fill_rect(int x, int y, int w, int h, bool on)
{
    for (int dy = 0; dy < h; ++dy) {
        for (int dx = 0; dx < w; ++dx) {
            put_pixel(x + dx, y + dy, on ? 1 : 0);
        }
    }
}

void display_hline(int x, int y, int w, bool on)
{
    display_fill_rect(x, y, w, 1, on);
}

void display_vline(int x, int y, int h, bool on)
{
    display_fill_rect(x, y, 1, h, on);
}

void display_line(int x0, int y0, int x1, int y1, bool on)
{
    int dx = x1 - x0, dy = y1 - y0;
    int sx = dx >= 0 ? 1 : -1, sy = dy >= 0 ? 1 : -1;
    dx = dx >= 0 ? dx : -dx;
    dy = dy >= 0 ? dy : -dy;
    int err = (dx > dy ? dx : -dy) / 2;
    for (;;) {
        put_pixel(x0, y0, on ? 1 : 0);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = err;
        if (e2 > -dx) {
            err -= dy;
            x0 += sx;
        }
        if (e2 < dy) {
            err += dx;
            y0 += sy;
        }
    }
}

void display_ellipse(int cx, int cy, int rx, int ry, bool filled, bool on)
{
    if (rx <= 0 || ry <= 0) {
        return;
    }
    for (int dy = -ry; dy <= ry; ++dy) {
        for (int dx = -rx; dx <= rx; ++dx) {
            const int nx = (dx * dx * 100) / (rx * rx);
            const int ny = (dy * dy * 100) / (ry * ry);
            const int d = nx + ny;
            if (filled ? (d <= 100) : (d <= 100 && d >= 52)) {
                put_pixel(cx + dx, cy + dy, on ? 1 : 0);
            }
        }
    }
}

void display_char(int x, int y, char c)
{
    if (c < 32 || c > 126) {
        return;
    }
    const uint8_t *glyph = _binary_ascii_bin_start + (c - 32) * 16;
    for (int row = 0; row < 16; ++row) {
        const uint8_t bits = glyph[row];
        for (int bit = 0; bit < 8; ++bit) {
            if (bits & (0x80u >> bit)) {
                put_pixel(x + bit, y + row, 1);
            }
        }
    }
}
