/* motion.c - two SG90 servos (pan/nod) + WS2812B strip as the robot's body
 * language. The strip and the servos share one 40 Hz task so both outputs stay
 * in sync with the state shown on the OLED.
 *
 * Wiring used here (all free on this board):
 *   WS2812B DIN   -> GPIO18 (RMT), 5 V + common ground
 *   SG90 pan PWM  -> GPIO10 (LEDC ch0), 5 V + common ground
 *   SG90 nod PWM  -> GPIO11 (LEDC ch1), 5 V + common ground
 *
 * Compile-time switch: CONFIG_COMPANION_ENABLE_MOTION. When it is off (or a
 * driver fails to start) every entry point becomes a no-op, so the rest of the
 * firmware keeps working without the mechanics installed.
 */
#include "motion.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#if CONFIG_COMPANION_ENABLE_MOTION

#include "driver/ledc.h"
#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"

#define MOTION_TAG "motion"

#define MOTION_LED_GPIO 18
#define MOTION_LED_COUNT CONFIG_COMPANION_LED_COUNT
#define MOTION_SERVO_PAN_GPIO 10
#define MOTION_SERVO_NOD_GPIO 11

#define MOTION_TICK_MS 25
#define MOTION_SERVO_FREQ_HZ 50
#define MOTION_SERVO_MIN_US 500
#define MOTION_SERVO_MAX_US 2500
#define MOTION_SERVO_DUTY_BITS LEDC_TIMER_14_BIT
#define MOTION_SERVO_DUTY_MAX 16384u
#define MOTION_SERVO_PERIOD_US 20000u

/* How long the "speaking" look survives after the last sentence started. */
#define MOTION_SPEAK_HOLD_US (2200 * 1000)
/* A nod impulse: dip for 220 ms, then come back up. */
#define MOTION_NOD_MS 220

typedef enum {
    MOTION_BOOT = 0,
    MOTION_IDLE,
    MOTION_LISTEN,
    MOTION_THINK,
    MOTION_SPEAK,
    MOTION_QUIET,
    MOTION_SLEEP,
} motion_mode_t;

static bool motion_ready;
static rmt_channel_handle_t led_channel;
static rmt_encoder_handle_t led_encoder;
static uint8_t led_pixels[MOTION_LED_COUNT * 3];

static volatile motion_mode_t motion_mode = MOTION_BOOT;
static volatile int64_t speak_until_us;
static volatile int64_t nod_start_us = -1;
static volatile int audio_level;

static float pan_deg = 90.0f;
static float nod_deg = 72.0f;

/* ------------------------------------------------------------------ helpers */

/* Triangle wave in [-128, 127] from a free-running phase. The strip only needs
 * a smooth back-and-forth ramp, so this avoids pulling in libm. */
static int tri_wave(uint32_t phase)
{
    const uint32_t p = phase & 0xFFu;
    if (p < 128u) {
        return (int)p * 2 - 128;
    }
    return (int)(255u - p) * 2 - 128;
}

static uint32_t servo_duty(float degrees)
{
    if (degrees < 0.0f) {
        degrees = 0.0f;
    }
    if (degrees > 180.0f) {
        degrees = 180.0f;
    }
    const uint32_t span = MOTION_SERVO_MAX_US - MOTION_SERVO_MIN_US;
    const uint32_t us =
        MOTION_SERVO_MIN_US + (uint32_t)((float)span * degrees / 180.0f + 0.5f);
    return (us * MOTION_SERVO_DUTY_MAX) / MOTION_SERVO_PERIOD_US;
}

static void servo_write(ledc_channel_t channel, float degrees)
{
    const uint32_t duty = servo_duty(degrees);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, channel, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, channel);
}

/* -------------------------------------------------------------------- setup */

static rmt_symbol_word_t ws_bit(uint16_t high_ticks, uint16_t low_ticks)
{
    rmt_symbol_word_t symbol = {0};
    symbol.level0 = 1;
    symbol.duration0 = high_ticks;
    symbol.level1 = 0;
    symbol.duration1 = low_ticks;
    return symbol;
}

static bool led_init(void)
{
    /* 10 MHz resolution -> one tick is 100 ns. WS2812B wants ~0.4 us / 0.8 us
     * high pulses; the strip tolerates this rounding comfortably. */
    const rmt_tx_channel_config_t channel_config = {
        .gpio_num = MOTION_LED_GPIO,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .mem_block_symbols = 64,
        .trans_queue_depth = 4,
    };
    esp_err_t err = rmt_new_tx_channel(&channel_config, &led_channel);
    if (err != ESP_OK) {
        ESP_LOGW(MOTION_TAG, "WS2812B RMT channel failed: %s", esp_err_to_name(err));
        return false;
    }

    const rmt_bytes_encoder_config_t encoder_config = {
        .bit0 = ws_bit(4, 9),
        .bit1 = ws_bit(8, 5),
        .flags.msb_first = 1,
    };
    err = rmt_new_bytes_encoder(&encoder_config, &led_encoder);
    if (err != ESP_OK) {
        ESP_LOGW(MOTION_TAG, "WS2812B encoder failed: %s", esp_err_to_name(err));
        return false;
    }

    err = rmt_enable(led_channel);
    if (err != ESP_OK) {
        ESP_LOGW(MOTION_TAG, "WS2812B enable failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

static bool servo_init(void)
{
    const ledc_timer_config_t timer_config = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = MOTION_SERVO_DUTY_BITS,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = MOTION_SERVO_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&timer_config);
    if (err != ESP_OK) {
        ESP_LOGW(MOTION_TAG, "servo timer failed: %s", esp_err_to_name(err));
        return false;
    }

    const ledc_channel_config_t pan_config = {
        .gpio_num = MOTION_SERVO_PAN_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = servo_duty(90.0f),
        .hpoint = 0,
    };
    err = ledc_channel_config(&pan_config);
    if (err != ESP_OK) {
        ESP_LOGW(MOTION_TAG, "pan servo failed: %s", esp_err_to_name(err));
        return false;
    }

    const ledc_channel_config_t nod_config = {
        .gpio_num = MOTION_SERVO_NOD_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_1,
        .timer_sel = LEDC_TIMER_0,
        .duty = servo_duty(72.0f),
        .hpoint = 0,
    };
    err = ledc_channel_config(&nod_config);
    if (err != ESP_OK) {
        ESP_LOGW(MOTION_TAG, "nod servo failed: %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

/* ------------------------------------------------------------------- output */

static void strip_show(void)
{
    /* WS2812B wants GRB order. */
    const rmt_transmit_config_t tx_config = {.loop_count = 0};
    const esp_err_t err = rmt_transmit(led_channel, led_encoder, led_pixels,
                                       sizeof(led_pixels), &tx_config);
    if (err != ESP_OK) {
        static int64_t last_error_log_us;
        const int64_t now_us = esp_timer_get_time();
        if (now_us - last_error_log_us > 2000000) {
            last_error_log_us = now_us;
            ESP_LOGW(MOTION_TAG, "WS2812B transmit failed: %s",
                     esp_err_to_name(err));
        }
        return;
    }
    rmt_tx_wait_all_done(led_channel, 20);
}

static void strip_set(int index, uint8_t r, uint8_t g, uint8_t b)
{
    led_pixels[index * 3 + 0] = g;
    led_pixels[index * 3 + 1] = r;
    led_pixels[index * 3 + 2] = b;
}

/* Scale a colour by 0..255 brightness. */
static void strip_set_scaled(int index, int r, int g, int b, int level)
{
    if (level < 0) {
        level = 0;
    }
    if (level > 255) {
        level = 255;
    }
    strip_set(index, (uint8_t)((r * level) / 255), (uint8_t)((g * level) / 255),
              (uint8_t)((b * level) / 255));
}

static void set_servo_target(float pan, float nod)
{
    /* Limit the slew rate so the little SG90s do not buzz or jump. */
    const float step = 3.0f;
    if (pan > pan_deg + step) {
        pan_deg += step;
    } else if (pan < pan_deg - step) {
        pan_deg -= step;
    } else {
        pan_deg = pan;
    }
    if (nod > nod_deg + step) {
        nod_deg += step;
    } else if (nod < nod_deg - step) {
        nod_deg -= step;
    } else {
        nod_deg = nod;
    }
    servo_write(LEDC_CHANNEL_0, pan_deg);
    servo_write(LEDC_CHANNEL_1, nod_deg);
}

static void render(const motion_mode_t mode, int64_t now_us, uint32_t tick)
{
    const int64_t nod_age_us = now_us - nod_start_us;
    const bool nodding = nod_start_us > 0 && nod_age_us >= 0 &&
                         nod_age_us < (int64_t)MOTION_NOD_MS * 1000;

    switch (mode) {
    case MOTION_LISTEN: {
        /* Steady green breath, head slightly up: "I am here, go on". */
        const int level = 40 + (tri_wave(tick * 3) + 128) * 150 / 255;
        for (int i = 0; i < MOTION_LED_COUNT; i++) {
            strip_set_scaled(i, 0, 255, 90, level);
        }
        set_servo_target(90.0f + (float)tri_wave(tick) * 0.05f, 78.0f);
        break;
    }
    case MOTION_THINK: {
        /* A blue comet chasing itself around the ring. */
        const int head = (int)((tick * 2) % MOTION_LED_COUNT);
        for (int i = 0; i < MOTION_LED_COUNT; i++) {
            int distance = (head - i + MOTION_LED_COUNT) % MOTION_LED_COUNT;
            int level = 255 - distance * 14;
            if (level < 0) {
                level = 0;
            }
            strip_set_scaled(i, 40, 120, 255, level);
        }
        set_servo_target(78.0f + (float)tri_wave(tick / 2) * 0.06f, 66.0f);
        break;
    }
    case MOTION_SPEAK: {
        /* Warm, voice-following pulse plus a nod per sentence. */
        const int base = 150 + (tri_wave(tick * 2) + 128) / 3;
        const int boost = audio_level * 100 / 32767;
        int level = base + boost;
        if (level > 255) {
            level = 255;
        }
        for (int i = 0; i < MOTION_LED_COUNT; i++) {
            const int wave = tri_wave(tick * 2 + (uint32_t)i * 6) / 4;
            strip_set_scaled(i, 255, 150, 60, level + wave);
        }
        const float dip = nodding ? -22.0f : 0.0f;
        set_servo_target(90.0f + (float)tri_wave(tick) * 0.04f, 74.0f + dip);
        break;
    }
    case MOTION_QUIET: {
        /* Dim red: muted, do not disturb. */
        for (int i = 0; i < MOTION_LED_COUNT; i++) {
            strip_set_scaled(i, 255, 0, 0, 22);
        }
        set_servo_target(90.0f, 70.0f);
        break;
    }
    case MOTION_SLEEP: {
        for (int i = 0; i < MOTION_LED_COUNT; i++) {
            strip_set_scaled(i, 0, 40, 255, 12);
        }
        set_servo_target(90.0f, 64.0f);
        break;
    }
    case MOTION_BOOT: {
        /* Quick sweep so the user sees the strip is alive. */
        const int head = (int)(tick * 4);
        for (int i = 0; i < MOTION_LED_COUNT; i++) {
            const int lit = (i < head % (MOTION_LED_COUNT + 1)) ? 90 : 0;
            strip_set_scaled(i, 0, 200, 255, lit);
        }
        set_servo_target(90.0f, 72.0f);
        break;
    }
    case MOTION_IDLE:
    default: {
        /* Slow warm breath + a lazy look around. */
        /* 2..120 over 6 s: 256 phase units at 40 Hz, so advance by 16/15 per
         * 25 ms tick. */
        const int level = 2 + (tri_wave(tick * 16 / 15) + 128) * 118 / 255;
        for (int i = 0; i < MOTION_LED_COUNT; i++) {
            strip_set_scaled(i, 255, 120, 40, level);
        }
        set_servo_target(90.0f + (float)tri_wave(tick / 3) * 0.11f,
                         74.0f + (float)tri_wave(tick / 4) * 0.05f);
        break;
    }
    }
}

static void motion_task(void *arg)
{
    (void)arg;
    uint32_t tick = 0;
    while (true) {
        const int64_t now_us = esp_timer_get_time();
        motion_mode_t mode = motion_mode;
        /* Speaking overrides the label for a moment so short sentences do not
         * flicker back to idle between two TTS chunks. */
        if (mode != MOTION_QUIET && mode != MOTION_SLEEP &&
            speak_until_us > now_us) {
            mode = MOTION_SPEAK;
        }
        render(mode, now_us, tick);
        strip_show();
        tick++;
        vTaskDelay(pdMS_TO_TICKS(MOTION_TICK_MS));
    }
}

/* --------------------------------------------------------------------- API */

void motion_init(void)
{
    if (motion_ready) {
        return;
    }
    if (!servo_init() || !led_init()) {
        ESP_LOGW(MOTION_TAG, "motion disabled: servo or LED driver did not start");
        return;
    }
    for (int i = 0; i < MOTION_LED_COUNT * 3; i++) {
        led_pixels[i] = 0;
    }
    strip_show();
    motion_ready = true;

    /* Visible self-test: white, red, green, blue, off. If the strip stays dark
     * during boot the problem is wiring or the 3.3 V data level, not the
     * animation code. */
    static const uint8_t pattern[4][3] = {
        {255, 255, 255}, {255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
    for (int step = 0; step < 4; step++) {
        for (int i = 0; i < MOTION_LED_COUNT; i++) {
            strip_set(i, pattern[step][0], pattern[step][1], pattern[step][2]);
        }
        strip_show();
        vTaskDelay(pdMS_TO_TICKS(400));
    }
    for (int i = 0; i < MOTION_LED_COUNT * 3; i++) {
        led_pixels[i] = 0;
    }
    strip_show();
    ESP_LOGI(MOTION_TAG, "LED self-test done (white/red/green/blue/off)");

    /* Servo self-test: two visible moves per axis. If nothing moves here, the
     * problem is the servo wiring or its 5 V supply, not the animation code. */
    ESP_LOGI(MOTION_TAG, "servo self-test: pan 60 -> 130, nod 92 -> 58");
    servo_write(LEDC_CHANNEL_0, 60.0f);
    servo_write(LEDC_CHANNEL_1, 92.0f);
    vTaskDelay(pdMS_TO_TICKS(600));
    servo_write(LEDC_CHANNEL_0, 130.0f);
    servo_write(LEDC_CHANNEL_1, 58.0f);
    vTaskDelay(pdMS_TO_TICKS(600));
    pan_deg = 90.0f;
    nod_deg = 74.0f;
    servo_write(LEDC_CHANNEL_0, pan_deg);
    servo_write(LEDC_CHANNEL_1, nod_deg);

    motion_mode = MOTION_IDLE;
    ESP_LOGI(MOTION_TAG,
             "servos pan=GPIO%d nod=GPIO%d, WS2812B %d LEDs on GPIO%d",
             MOTION_SERVO_PAN_GPIO, MOTION_SERVO_NOD_GPIO, MOTION_LED_COUNT,
             MOTION_LED_GPIO);
    xTaskCreate(motion_task, "motion", 3072, NULL, 3, NULL);
}

void motion_set_state(const char *state_label)
{
    if (!motion_ready || state_label == NULL) {
        return;
    }
    ESP_LOGI(MOTION_TAG, "state -> %s", state_label);
    motion_mode_t next = MOTION_IDLE;
    if (strcmp(state_label, "在听") == 0) {
        next = MOTION_LISTEN;
    } else if (strcmp(state_label, "思考中") == 0) {
        next = MOTION_THINK;
    } else if (strcmp(state_label, "说话") == 0) {
        next = MOTION_SPEAK;
        speak_until_us = esp_timer_get_time() + MOTION_SPEAK_HOLD_US;
    } else if (strcmp(state_label, "保持安静") == 0) {
        next = MOTION_QUIET;
    } else if (strcmp(state_label, "休眠") == 0) {
        next = MOTION_SLEEP;
    } else if (strcmp(state_label, "启动中") == 0) {
        next = MOTION_BOOT;
    } else {
        next = MOTION_IDLE;
    }
    motion_mode = next;
}

void motion_note_answer(void)
{
    if (!motion_ready) {
        return;
    }
    nod_start_us = esp_timer_get_time();
    speak_until_us = nod_start_us + MOTION_SPEAK_HOLD_US;
}

void motion_note_audio_level(int level)
{
    if (level < 0) {
        level = 0;
    }
    audio_level = level;
}

#else /* !CONFIG_COMPANION_ENABLE_MOTION */

void motion_init(void) {}
void motion_set_state(const char *state_label) { (void)state_label; }
void motion_note_answer(void) {}
void motion_note_audio_level(int level) { (void)level; }

#endif
