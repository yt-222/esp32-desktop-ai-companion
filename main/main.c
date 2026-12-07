#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <math.h>

#include "driver/i2s_std.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_netif.h"
#include "esp_websocket_client.h"
#include "display.h"
#include "face.h"
#include "http_keepalive.h"
#include "motion.h"
#include "esp_crt_bundle.h"
#include "esp_timer.h"
#include "cJSON.h"
#include "esp_wifi.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"
#include "esp_vfs_usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define ASR_UART_NUM UART_NUM_1
#define ASR_UART_TX_GPIO 43
#define ASR_UART_RX_GPIO 44
#define ASR_UART_BAUD_RATE 115200
#define UART_BUFFER_SIZE 256

#define MIC_I2S_PORT I2S_NUM_0
#define MIC_BCLK_GPIO 4
#define MIC_WS_GPIO 5
#define MIC_DATA_GPIO 6
#define MIC_SAMPLE_RATE 16000
#define MIC_MAX_RECORD_SECONDS 15
/* ASRPRO has already consumed the wake word, so only a short settle is needed
 * here; the old 1000 ms pre-roll cut the first half of the user's sentence off
 * (measured 2026-11-22: only "怎么样啊？" reached the ASR). */
#define MIC_WAKE_RESPONSE_DELAY_MS 350
#define MIC_MAX_FRAMES (MIC_SAMPLE_RATE * MIC_MAX_RECORD_SECONDS)
#define MIC_FRAMES_PER_READ 256
#define MIC_VAD_FRAME_MS 20
#define MIC_VAD_FRAME_SAMPLES (MIC_SAMPLE_RATE * MIC_VAD_FRAME_MS / 1000)
#define MIC_VAD_START_FRAMES 3
#define MIC_SILENCE_DURATION_MS 600
#define MIC_SILENCE_FRAME_COUNT (MIC_SILENCE_DURATION_MS / MIC_VAD_FRAME_MS)
#define MIC_VAD_RMS_THRESHOLD 100
/*
 * Adaptive VAD thresholds. MIC_VAD_RMS_THRESHOLD above is the ceiling, not the
 * working point: it assumes the talker sits right next to the mic (raw RMS 100
 * = -50 dBFS). Measured speech from 1 m away is RMS 40..70 (energy 0.5M..1.5M),
 * so a fixed 100 never fires and the turn ends with "No speech detected".
 * The threshold therefore follows the learned noise floor:
 *
 *     start = clamp(noise * 2.2, 40, 100)
 *     keep  = clamp(noise * 1.2, 24, 70)   (hysteresis, ~6 dB below start)
 *
 * Only blocks below the current start threshold feed the noise estimate, so a
 * loud sentence cannot drag the floor up and mask the next sentence.
 */
#define MIC_VAD_NOISE_SHIFT 6
#define MIC_VAD_NOISE_DOWN_SHIFT 2
#define MIC_VAD_NOISE_SEED_RMS 30
#define MIC_VAD_NOISE_SEED_BLOCKS 25
#define MIC_VAD_NOISE_MAX 120
#define MIC_VAD_START_MULT_NUM 22
#define MIC_VAD_START_MULT_DEN 10
#define MIC_VAD_KEEP_MULT_NUM 12
#define MIC_VAD_KEEP_MULT_DEN 10
#define MIC_VAD_START_RMS_MIN 22
#define MIC_VAD_KEEP_RMS_MIN 14
/*
 * The I2S channel emits a startup transient for the first ~100 ms, which used
 * to be classified as speech on the very first blocks (measured 2026-11-22
 * 22:07: block 4 energy 600k-880k right after the channel opened). Ignore that
 * window for speech decisions.
 */
#define MIC_VAD_SETTLE_BLOCKS 10
/* A turn needs at least this many voiced 20 ms blocks (120 ms) to be real. */
#define MIC_VAD_MIN_VOICED_BLOCKS 6
/* Give up after 3 s of uninterrupted silence instead of burning all 15 s. */
#define MIC_VAD_NO_SPEECH_ABORT_FRAMES (MIC_SAMPLE_RATE * 3)
/*
 * Always-listen mode keeps the microphone open and restarts the capture
 * whenever this much silence passed with no speech at all. 10 s stays below
 * MIC_MAX_FRAMES (15 s) so a quiet room never ends up as a "maximum duration"
 * recording that would get uploaded as if it were speech.
 */
#define MIC_ALWAYS_LISTEN_WAIT_SECONDS 10
/*
 * Conversation session: the microphone is only open after the wake word
 * ("小诺同学", detected by the ASRPRO board) and closes again after this many
 * seconds without anything being said, so background talk in the room never
 * reaches the ASR backend on its own.
 */
#define MIC_SESSION_IDLE_SECONDS 180
/* Said whenever the session parks itself: after the idle timeout or when the
 * user asks for quiet. */
#define MIC_FAREWELL_TEXT "我去休息了，有需要随时叫我哟。"
/* A stop phrase contains the wake name, so the ASRPRO re-fires WAKE right after
 * it. Ignore wakes for this long so "别说了" cannot reopen the microphone. */
#define MIC_QUIET_WAKE_GUARD_MS 3000
/*
 * The INMP441 is fixed-gain: normal speech at conversational distance measures
 * only -42..-40 dBFS, while the ASRPRO prompt tone in the same recording peaks
 * near -11 dBFS. A constant gain therefore either clips the prompt or leaves
 * speech too quiet. This front end instead:
 *   1. high-passes the raw samples (one-pole, ~30 Hz) to drop DC/rumble,
 *   2. derives the gain from the chunk RMS, aiming at MIC_DSP_TARGET_RMS
 *      (about -20 dBFS) and clamping the gain to [1x, 64x],
 *   3. keeps unity gain while the chunk RMS is below MIC_DSP_GATE_RMS so the
 *      noise floor is never amplified,
 *   4. smooths the gain per 16 ms chunk and interpolates it per sample, and
 *   5. passes the result through a soft knee so boosted peaks cannot wrap.
 */
#define MIC_DSP_TARGET_RMS 3300          /* about -19.9 dBFS */
#define MIC_DSP_MIN_GAIN_Q8 256          /* 1.0x */
#define MIC_DSP_MAX_GAIN_Q8 (160 * 256)  /* 1.5-2 m speech lands at RMS 25-35 */
#define MIC_DSP_GATE_RMS 18               /* below this RMS the chunk stays at 1x */
#define MIC_DSP_HP_SHIFT 8               /* one-pole high-pass coefficient 253/256 */
#define MIC_DSP_SOFT_KNEE 26000

/*
 * VAD runs on the *high-passed raw* (pre-gain) samples so the thresholds keep a
 * fixed meaning in dBFS. After speech starts, the keep threshold drops to the
 * lower value (hysteresis), so one quiet syllable no longer restarts the 1.5 s
 * silence counter.
 */
#define MIC_VAD_KEEP_RMS_THRESHOLD 70
#define WAV_HEADER_SIZE 44
#define WAV_STREAM_CHUNK_BYTES 512

/*
 * MAX98357A playback path. The microphone owns I2S0, so the amplifier gets its
 * own controller (I2S1) and its own pins. GAIN on the module selects the analog
 * gain (floating = 9 dB); SD must be pulled high or driven high for the amp to
 * leave shutdown. The firmware writes 16-bit stereo frames at 16 kHz because
 * the MAX98357A expects a standard I2S stream; mono samples are duplicated into
 * both slots so the module's L/R selection does not matter.
 */
#define SPK_I2S_PORT I2S_NUM_1
#define SPK_I2S_BCLK_GPIO 15
#define SPK_I2S_LRCK_GPIO 16
#define SPK_I2S_DOUT_GPIO 17
#define SPK_SAMPLE_RATE MIC_SAMPLE_RATE
#define SPK_CHUNK_FRAMES 256
/* 8 x 1024 frames of DMA plus a little slack. */
#define SPK_DRAIN_MS 560
/* Stay deaf for this long after our own reply, so room echo cannot trigger a
 * new turn. */
#define MIC_POST_PLAY_COOLDOWN_US (1200 * 1000)
/* Playback cushion for streamed TTS: 500 ms at 16 kHz. */
#define TTS_PREBUFFER_SAMPLES 2560
/* One TTS answer is buffered whole so the padded silence can be trimmed
 * and the level lifted to a fixed peak before it reaches the amp. */
#define TTS_MAX_SAMPLES (MIC_SAMPLE_RATE * 20)
/* Peak the answer lands on after normalisation. 28000 (-1.4 dBFS) was too
 * loud on the 3 W speaker; 18000 is about -5.2 dBFS. */
#define TTS_TARGET_PEAK 18000
#define TTS_PLAY_CHUNK 512
#define SPK_SINE_BITS 10
#define SPK_SINE_SIZE (1 << SPK_SINE_BITS)
#define SPK_SELF_TEST_ON_BOOT 0
/* Host clips are buffered in PSRAM before playback; cap guards the 8 MB pool. */
#define HOST_PCM_MAX_BYTES (4u * 1024u * 1024u)

/* Wi-Fi / LAN server (values come from Kconfig, see main/Kconfig.projbuild). */
#define COMPANION_WIFI_CONNECT_TIMEOUT_MS 20000
#define COMPANION_HTTP_TIMEOUT_MS 5000

static const char *TAG = "companion";

/* ---- face on the 1.3" SH1106 (SDA=GPIO8 SCL=GPIO9) --------------------- */
static void ui_state(const char *state)
{
    /* One label drives the OLED face, the servos and the LED ring. */
    face_set_state(state);
    motion_set_state(state);
}

static void ui_line(int line, const char *text)
{
    /* The panel shows expressions now; words go to the serial log only. */
    (void)line;
    (void)text;
}

/* Set once the user says they are going to rest; from then on only an explicit
 * "小诺同学" brings the robot back. */
static bool sleeping;
static EventGroupHandle_t wifi_events;
static char wifi_ip[16] = "0.0.0.0";

static int32_t i2s_samples[MIC_FRAMES_PER_READ * 2];
static int32_t hp_samples[MIC_FRAMES_PER_READ];
static int16_t *pcm_samples;
static int32_t hp_state_in;
static int32_t hp_state_out;
static i2s_chan_handle_t speaker_channel;
static int16_t sine_table[SPK_SINE_SIZE];
static int16_t speaker_stereo[SPK_CHUNK_FRAMES * 2];
/* Set when the last playback sample has been queued to I2S. Without AEC the
 * microphone hears the tail of our own reply, which used to start another turn
 * 0.8 s later (measured 2026-11-24 16:48: "不写注释。"). */
static volatile int64_t last_playback_end_us;
static volatile bool speaking;
static volatile bool speak_abort;
static SemaphoreHandle_t session_sem;
/* set by the TTS worker: true for every sentence after the first */
static volatile bool tts_skip_lead;

static void speaker_build_sine_table(void)
{
    for (int i = 0; i < SPK_SINE_SIZE; ++i) {
        const float radians =
            2.0f * 3.14159265358979f * (float)i / (float)SPK_SINE_SIZE;
        sine_table[i] = (int16_t)(32767.0f * sinf(radians));
    }
}

static void speaker_init(void)
{
    i2s_chan_config_t channel_config = I2S_CHANNEL_DEFAULT_CONFIG(
        SPK_I2S_PORT, I2S_ROLE_MASTER);
    channel_config.auto_clear = true;
    /* A deeper DMA ring (8 x 512 frames = 256 ms) absorbs scheduler and PSRAM
     * stalls so playback never starves once the buffer is full. */
    /* 16 x 1024 frames = 1.024 s of slack. The old 8 x 512 (256 ms) ran dry
     * whenever a TLS record took longer than that to arrive, which is heard as
     * chopped-up speech (reported 2026-11-24 16:37). */
    channel_config.dma_desc_num = 8;
    channel_config.dma_frame_num = 1024;
    ESP_ERROR_CHECK(i2s_new_channel(&channel_config, &speaker_channel, NULL));

    const i2s_std_config_t standard_config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SPK_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = (gpio_num_t)SPK_I2S_BCLK_GPIO,
            .ws = (gpio_num_t)SPK_I2S_LRCK_GPIO,
            .dout = (gpio_num_t)SPK_I2S_DOUT_GPIO,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(speaker_channel, &standard_config));
    ESP_ERROR_CHECK(i2s_channel_enable(speaker_channel));
}

/* Drop whatever is still queued in the I2S DMA: used when a wake word cuts an
 * answer short, otherwise the buffered ~1 s keeps playing. */
static void speaker_flush(void)
{
    if (speaker_channel == NULL) {
        return;
    }
    i2s_channel_disable(speaker_channel);
    vTaskDelay(pdMS_TO_TICKS(20));
    i2s_channel_enable(speaker_channel);
}

static void speaker_write_mono(const int16_t *samples, size_t frames)
{
    while (frames > 0) {
        const size_t batch = frames < SPK_CHUNK_FRAMES ? frames : SPK_CHUNK_FRAMES;
        int32_t peak = 0;
        for (size_t i = 0; i < batch; ++i) {
            const int32_t magnitude = samples[i] < 0 ? -samples[i] : samples[i];
            if (magnitude > peak) {
                peak = magnitude;
            }
            speaker_stereo[i * 2] = samples[i];
            speaker_stereo[i * 2 + 1] = samples[i];
        }
        /* The LED ring follows the voice while the robot talks. */
        motion_note_audio_level(peak);
    face_note_audio_level(peak);
        size_t written = 0;
        ESP_ERROR_CHECK(i2s_channel_write(speaker_channel, speaker_stereo,
                                          batch * 2 * sizeof(int16_t),
                                          &written, portMAX_DELAY));
        samples += batch;
        frames -= batch;
    }
}

static void speaker_play_tone(uint32_t frequency_hz, uint32_t duration_ms,
                              int32_t amplitude)
{
    static int16_t block[SPK_CHUNK_FRAMES];
    const size_t total_frames =
        (size_t)SPK_SAMPLE_RATE * duration_ms / 1000;
    const uint32_t phase_step = (uint32_t)(
        ((uint64_t)frequency_hz << 32) / (uint64_t)SPK_SAMPLE_RATE);
    const size_t ramp_frames = SPK_SAMPLE_RATE / 125; /* 8 ms */
    uint32_t phase = 0;

    for (size_t done = 0; done < total_frames; done += SPK_CHUNK_FRAMES) {
        const size_t batch =
            (total_frames - done) < SPK_CHUNK_FRAMES ? (total_frames - done)
                                                     : SPK_CHUNK_FRAMES;
        for (size_t i = 0; i < batch; ++i) {
            const size_t index = phase >> (32 - SPK_SINE_BITS);
            int32_t value = ((int32_t)sine_table[index] * amplitude) / 32767;
            const size_t position = done + i;
            if (position < ramp_frames) {
                value = value * (int32_t)position / (int32_t)ramp_frames;
            } else if (total_frames - position < ramp_frames) {
                value = value * (int32_t)(total_frames - position) /
                        (int32_t)ramp_frames;
            }
            block[i] = (int16_t)value;
            phase += phase_step;
        }
        speaker_write_mono(block, batch);
    }
    ESP_LOGI(TAG, "Tone %u Hz for %u ms played", (unsigned)frequency_hz,
             (unsigned)duration_ms);
}

static void __attribute__((unused)) speaker_self_test(void)
{
    speaker_play_tone(1000, 600, 8000);
    speaker_play_tone(1500, 300, 8000);
    speaker_play_tone(800, 300, 8000);
    ESP_LOGI(TAG, "Speaker self-test done: 1 kHz 600 ms, 1.5 kHz 300 ms, "
                  "800 Hz 300 ms at -12 dBFS");
}

/*
 * Host-to-speaker playback. The PC writes a text marker followed by raw
 * 16 kHz/16-bit/mono PCM on stdin:
 *
 *     PCM_BEGIN:<byte_count>:<checksum>\n  <byte_count bytes of PCM>
 *
 * where <checksum> is the 31-multiply roll used by host_pcm_checksum() printed
 * as eight hex digits (a wrong or zero value skips the check). Parsing stops at
 * the declared byte count, so PCM payload bytes that happen to be 0x0A are
 * never mistaken for the end of a line.
 *
 * The clip is downloaded into PSRAM in full and only then played, so USB
 * scheduling jitter cannot starve the I2S DMA ring and serial traffic is
 * finished before the first sample reaches the amplifier.
 */
static uint32_t host_pcm_checksum(const uint8_t *data, size_t length)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < length; ++i) {
        sum = sum * 31u + (uint32_t)data[i];
    }
    return sum;
}

static void host_play_pcm(uint32_t total_bytes, uint32_t expected_checksum)
{
    if (total_bytes == 0 || (total_bytes & 1u) != 0 ||
        total_bytes > HOST_PCM_MAX_BYTES) {
        ESP_LOGW(TAG, "Host PCM rejected: %u bytes", (unsigned)total_bytes);
        printf("\nPCM_REJECTED:%u\n", (unsigned)total_bytes);
        fflush(stdout);
        return;
    }

    uint8_t *buffer = heap_caps_malloc(total_bytes,
                                       MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buffer == NULL) {
        ESP_LOGW(TAG, "Host PCM: PSRAM allocation of %u bytes failed",
                 (unsigned)total_bytes);
        printf("\nPCM_REJECTED:%u\n", (unsigned)total_bytes);
        fflush(stdout);
        return;
    }

    /* Phase 1: download the whole clip into PSRAM. Nothing is played yet, so
     * USB jitter cannot starve the I2S ring. Yielding every 8 KB keeps the
     * idle task fed, otherwise the task watchdog fires during a fast upload. */
    uint32_t received = 0;
    uint32_t next_yield = 0;
    while (received < total_bytes) {
        const size_t got =
            fread(buffer + received, 1, total_bytes - received, stdin);
        if (got == 0) {
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        received += (uint32_t)got;
        if (received >= next_yield) {
            next_yield = received + 8192u;
            vTaskDelay(1);
        }
    }

    const uint32_t checksum = host_pcm_checksum(buffer, total_bytes);
    if (expected_checksum != 0 && checksum != expected_checksum) {
        ESP_LOGW(TAG, "Host PCM checksum mismatch: got %08x expected %08x",
                 (unsigned)checksum, (unsigned)expected_checksum);
        printf("\nPCM_CRC_MISMATCH:%u\n", (unsigned)total_bytes);
        fflush(stdout);
        heap_caps_free(buffer);
        return;
    }

    ESP_LOGI(TAG, "Host PCM buffered: %u bytes (%u ms of audio), checksum %08x",
             (unsigned)total_bytes, (unsigned)(total_bytes / 32u),
             (unsigned)checksum);

    /* Phase 2: play straight from PSRAM, no further serial traffic. */
    speaker_write_mono((const int16_t *)buffer, total_bytes / 2);
    heap_caps_free(buffer);

    printf("\nPCM_PLAYED:%u\n", (unsigned)total_bytes);
    fflush(stdout);
}

static void host_audio_task(void *arg)
{
    (void)arg;
    fcntl(fileno(stdin), F_SETFL, O_NONBLOCK);
    char line[64];
    size_t line_len = 0;
    while (true) {
        const int value = fgetc(stdin);
        if (value == EOF) {
            /* pdMS_TO_TICKS(5) can be 0 ticks at CONFIG_FREERTOS_HZ=100, which
             * turns this into a busy loop that starves IDLE0 and the init task
             * (Wi-Fi never starts). Always yield at least one tick. */
            vTaskDelay(pdMS_TO_TICKS(5) > 0 ? pdMS_TO_TICKS(5) : 1);
            continue;
        }
        if (value == '\n' || value == '\r') {
            line[line_len] = '\0';
            if (line_len > 10 && strncmp(line, "PCM_BEGIN:", 10) == 0) {
                char *end = NULL;
                const uint32_t bytes =
                    (uint32_t)strtoul(line + 10, &end, 10);
                uint32_t checksum = 0;
                if (end != NULL && *end == ':') {
                    checksum = (uint32_t)strtoul(end + 1, NULL, 16);
                }
                ESP_LOGI(TAG, "Host PCM request: %u bytes, checksum %08x",
                         (unsigned)bytes, (unsigned)checksum);
                host_play_pcm(bytes, checksum);
            } else if (line_len > 0) {
                ESP_LOGI(TAG, "Host line: %s", line);
            }
            line_len = 0;
        } else if (line_len + 1 < sizeof(line)) {
            line[line_len++] = (char)value;
        } else {
            line_len = 0; /* overlong line: drop it */
        }
    }
}

static int32_t high_pass(int32_t sample)
{
    const int32_t acc = hp_state_out + sample - hp_state_in;
    hp_state_in = sample;
    hp_state_out = (244 * acc) >> MIC_DSP_HP_SHIFT;
    return hp_state_out;
}

static uint32_t integer_sqrt(uint32_t value)
{
    uint32_t result = 0;
    uint32_t bit = 1u << 30;
    while (bit > value) {
        bit >>= 2;
    }
    while (bit != 0) {
        if (value >= result + bit) {
            value -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
        bit >>= 2;
    }
    return result;
}

static int16_t soft_limit(int32_t value, uint32_t *limited_samples)
{
    const int32_t knee = MIC_DSP_SOFT_KNEE;
    const int32_t span = INT16_MAX - knee;
    int32_t magnitude = value < 0 ? -value : value;
    if (magnitude <= knee) {
        return (int16_t)value;
    }
    ++(*limited_samples);
    const int32_t over = magnitude - knee;
    magnitude = knee + (over * span) / (over + span);
    return (int16_t)(value < 0 ? -magnitude : magnitude);
}

static void write_le16(uint8_t *buffer, size_t offset, uint16_t value)
{
    buffer[offset] = (uint8_t)value;
    buffer[offset + 1] = (uint8_t)(value >> 8);
}

static void write_le32(uint8_t *buffer, size_t offset, uint32_t value)
{
    buffer[offset] = (uint8_t)value;
    buffer[offset + 1] = (uint8_t)(value >> 8);
    buffer[offset + 2] = (uint8_t)(value >> 16);
    buffer[offset + 3] = (uint8_t)(value >> 24);
}

static void make_wav_header_at(uint8_t header[WAV_HEADER_SIZE], uint32_t frames,
                               uint32_t rate)
{
    const uint32_t data_bytes = frames * sizeof(int16_t);
    const uint32_t byte_rate = rate * sizeof(int16_t);

    header[0] = 'R'; header[1] = 'I'; header[2] = 'F'; header[3] = 'F';
    write_le32(header, 4, 36 + data_bytes);
    header[8] = 'W'; header[9] = 'A'; header[10] = 'V'; header[11] = 'E';
    header[12] = 'f'; header[13] = 'm'; header[14] = 't'; header[15] = ' ';
    write_le32(header, 16, 16);
    write_le16(header, 20, 1);
    write_le16(header, 22, 1);
    write_le32(header, 24, rate);
    write_le32(header, 28, byte_rate);
    write_le16(header, 32, sizeof(int16_t));
    write_le16(header, 34, 16);
    header[36] = 'd'; header[37] = 'a'; header[38] = 't'; header[39] = 'a';
    write_le32(header, 40, data_bytes);
}

static void make_wav_header(uint8_t header[WAV_HEADER_SIZE], uint32_t frames)
{
    make_wav_header_at(header, frames, MIC_SAMPLE_RATE);
}

/* ---------------------------------------------------------------------------
 * Cloud pipeline: the board talks to cloud APIs directly, no PC in the loop.
 *
 *   record -> POST <base>/audio/transcriptions   (multipart WAV)  -> text
 *          -> POST <llm_base>/chat/completions   (JSON)           -> reply
 *          -> POST <base>/audio/speech           (JSON, streamed) -> PCM 16 kHz
 * ------------------------------------------------------------------------- */
#if CONFIG_COMPANION_PIPELINE_CLOUD

#define CLOUD_HTTP_TIMEOUT_MS 20000
#define CLOUD_SYSTEM_PROMPT \
    "你是桌面语音陪伴机器人“小诺”，住在用户桌上，是个话不多但很机灵的小伙伴。" \
    "用中文口语回答，像朋友聊天：一两句话说清重点，一般 20-50 个字，" \
    "对方想多聊时可以多说两句。不要列条目、不要客套、不要复述对方的话。" \
    "你没有联网，查不到实时信息（天气、新闻、比分、股价等），被问到时直接说" \
    "“我连不上网，看不到这个”，不要猜、不要编。" \
    "如果没听清或问题不完整，就用一句话问回去，不要瞎猜着答。" \
    "每次回答最前面必须加一个情绪标签，从 happy/sad/angry/shy/surprise/" \
    "think/thanks/ask/neutral 里选一个，写成 <happy> 这种形式，标签不会被读出来。" \
    "例如：<happy>那你今晚想吃点什么？"

static char cloud_response[4096];

/* Conversation memory: the model is stateless, so the last few exchanges ride
 * along with every request. Without this "再讲一个" or "为什么" reached the model
 * with no idea what had just been said, which is what made the answers read as
 * nonsense on 2026-12-07. Three turns is enough for pronouns to resolve and
 * still keeps the request small (~1 KB). */
#define HISTORY_TURNS 3
#define HISTORY_USER_BYTES 192
#define HISTORY_BOT_BYTES 320
static char history_user[HISTORY_TURNS][HISTORY_USER_BYTES];
static char history_bot[HISTORY_TURNS][HISTORY_BOT_BYTES];
static int history_count;
static int history_head;
/* The streamed answer, collected so it can be remembered as a whole. */
static char reply_accum[HISTORY_BOT_BYTES * 2];
static size_t reply_accum_used;

static void history_push(const char *user, const char *bot)
{
    if (user == NULL || user[0] == '\0' || bot == NULL || bot[0] == '\0') {
        return;
    }
    snprintf(history_user[history_head], HISTORY_USER_BYTES, "%s", user);
    snprintf(history_bot[history_head], HISTORY_BOT_BYTES, "%s", bot);
    history_head = (history_head + 1) % HISTORY_TURNS;
    if (history_count < HISTORY_TURNS) {
        history_count++;
    }
}

static void history_append(cJSON *messages)
{
    for (int i = 0; i < history_count; i++) {
        const int slot = (history_head + HISTORY_TURNS - history_count + i) % HISTORY_TURNS;
        cJSON *past_user = cJSON_CreateObject();
        cJSON_AddStringToObject(past_user, "role", "user");
        cJSON_AddStringToObject(past_user, "content", history_user[slot]);
        cJSON_AddItemToArray(messages, past_user);
        cJSON *past_bot = cJSON_CreateObject();
        cJSON_AddStringToObject(past_bot, "role", "assistant");
        cJSON_AddStringToObject(past_bot, "content", history_bot[slot]);
        cJSON_AddItemToArray(messages, past_bot);
    }
}

static const char *cloud_voice_base(void)
{
    return CONFIG_COMPANION_CLOUD_BASE_URL;
}

static const char *cloud_llm_base(void)
{
    return CONFIG_COMPANION_LLM_BASE_URL[0] != '\0'
        ? CONFIG_COMPANION_LLM_BASE_URL : CONFIG_COMPANION_CLOUD_BASE_URL;
}

static const char *cloud_llm_key(void)
{
    return CONFIG_COMPANION_LLM_API_KEY[0] != '\0'
        ? CONFIG_COMPANION_LLM_API_KEY : CONFIG_COMPANION_CLOUD_API_KEY;
}

static bool cloud_open(esp_http_client_handle_t *client, const char *url,
                       const char *key, const char *content_type,
                       int content_length)
{
    static char auth[192];
    snprintf(auth, sizeof(auth), "Bearer %s", key);

    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = CLOUD_HTTP_TIMEOUT_MS,
        .buffer_size = 2048,
        .buffer_size_tx = 2048,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    *client = esp_http_client_init(&config);
    if (*client == NULL) {
        ESP_LOGE(TAG, "cloud: http init failed for %s", url);
        return false;
    }
    esp_http_client_set_header(*client, "Authorization", auth);
    esp_http_client_set_header(*client, "Content-Type", content_type);
    if (esp_http_client_open(*client, content_length) != ESP_OK) {
        face_express("故障");
    face_shake(400);
    ESP_LOGE(TAG, "cloud: cannot connect %s (free heap %u, largest internal %u)",
                 url, (unsigned)esp_get_free_heap_size(),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        esp_http_client_cleanup(*client);
        *client = NULL;
        return false;
    }
    return true;
}

static int cloud_read_body(esp_http_client_handle_t client, char *out,
                           size_t out_size)
{
    esp_http_client_fetch_headers(client);
    int total = 0;
    while (total < (int)out_size - 1) {
        const int read = esp_http_client_read(client, out + total,
                                              (int)out_size - 1 - total);
        if (read <= 0) {
            break;
        }
        total += read;
    }
    out[total] = '\0';
    return total;
}

/* One persistent TLS connection serves ASR and TTS: they talk to the same
 * host, and each esp_http_client_open() would otherwise pay a fresh ~300 ms
 * handshake. The LLM stream still uses esp_http_client (SSE parsing). */
typedef struct {
    char *buffer;
    size_t capacity;
    size_t length;
} ka_sink_t;

static bool ka_sink_cb(const uint8_t *data, size_t length, void *ctx)
{
    ka_sink_t *sink = (ka_sink_t *)ctx;
    const size_t room = sink->capacity - 1u - sink->length;
    if (length > room) {
        length = room;
    }
    memcpy(sink->buffer + sink->length, data, length);
    sink->length += length;
    sink->buffer[sink->length] = '\0';
    return true;
}

/* Two connections, not one: the TTS worker streams a sentence while the
 * session task is still reading the LLM stream, and sharing a single
 * esp_tls_t between them double-freed its buffers (tlsf assert in
 * esp_tls_conn_destroy, 2026-12-07 17:21). ASR and the LLM share the session
 * connection because they never overlap. */
static ka_conn_t conn_session;
static ka_conn_t conn_tts;

static ka_conn_t *cloud_conn_tts(void)
{
    return &conn_tts;
}

static ka_conn_t *cloud_conn(void)
{
    static bool ready;
    if (!ready) {
        ka_init(&conn_session);
        ka_init(&conn_tts);
        ready = true;
    }
    return &conn_session;
}

/* Splits the configured base URL into host/port and its path prefix
 * (for example "https://api.siliconflow.cn/v1" -> host + "/v1"). */
static bool cloud_endpoint(char *host, size_t host_size, int *port,
                           char *prefix, size_t prefix_size)
{
    return ka_parse_url(cloud_voice_base(), host, host_size, port, prefix,
                        prefix_size);
}

/* Upload the captured utterance and return the recognised text. */
static bool cloud_asr(uint32_t frames, char *text, size_t text_size)
{
    if (CONFIG_COMPANION_CLOUD_API_KEY[0] == '\0') {
        ESP_LOGE(TAG, "cloud: no API key configured");
        return false;
    }
    static char url[192];
    snprintf(url, sizeof(url), "%s/audio/transcriptions", cloud_voice_base());

    static const char boundary[] = "----companion7f3a";
    static char head[384];
    const int head_len = snprintf(
        head, sizeof(head),
        "--%s\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n%s\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"file\"; "
        "filename=\"speech.wav\"\r\nContent-Type: audio/wav\r\n\r\n",
        boundary, CONFIG_COMPANION_ASR_MODEL, boundary);
    static char tail[64];
    const int tail_len = snprintf(tail, sizeof(tail), "\r\n--%s--\r\n", boundary);

    /* Upload at the native 16 kHz. The 8 kHz half-rate upload saved ~0.4 s but
     * cost accuracy on fricatives ("你会什么功能" came back as "你会什么工"),
     * and a wrong transcript makes every later stage look stupid. */
    uint8_t wav_header[WAV_HEADER_SIZE];
    make_wav_header_at(wav_header, frames, MIC_SAMPLE_RATE);
    const uint32_t pcm_bytes = frames * sizeof(int16_t);
    const int content_length =
        head_len + WAV_HEADER_SIZE + (int)pcm_bytes + tail_len;

    static char content_type[96];
    snprintf(content_type, sizeof(content_type),
             "multipart/form-data; boundary=%s", boundary);

    /* Timed because upload bandwidth, not the model, dominates this step:
     * 2026-11-22 a 100 KB clip took 3.9 s end to end with modem sleep on. */
    const int64_t asr_started_us = esp_timer_get_time();

    /* ka_post needs one contiguous body, so the multipart envelope, the WAV
     * header and the PCM ride in a single PSRAM buffer. */
    uint8_t *request = heap_caps_malloc((size_t)content_length,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char host[128];
    char prefix[96];
    int port = 443;
    bool ok = false;
    if (request == NULL) {
        ESP_LOGE(TAG, "cloud: no PSRAM for the ASR request");
        return false;
    }
    if (!cloud_endpoint(host, sizeof(host), &port, prefix, sizeof(prefix))) {
        ESP_LOGE(TAG, "cloud: cannot parse the base URL");
        goto done;
    }
    {
        uint8_t *cursor = request;
        memcpy(cursor, head, (size_t)head_len);
        cursor += head_len;
        memcpy(cursor, wav_header, WAV_HEADER_SIZE);
        cursor += WAV_HEADER_SIZE;
        memcpy(cursor, pcm_samples, pcm_bytes);
        cursor += pcm_bytes;
        memcpy(cursor, tail, (size_t)tail_len);
    }

    ka_sink_t sink = {cloud_response, sizeof(cloud_response), 0};
    cloud_response[0] = '\0';
    char path[160];
    snprintf(path, sizeof(path), "%s/audio/transcriptions", prefix);
    const int status =
        ka_post(cloud_conn(), host, port, path, content_type,
                CONFIG_COMPANION_CLOUD_API_KEY, request, (size_t)content_length,
                ka_sink_cb, &sink);
    ESP_LOGI(TAG, "Cloud ASR upload: %lld ms for %d bytes",
             (long long)((esp_timer_get_time() - asr_started_us) / 1000),
             content_length);
    ESP_LOGI(TAG, "Cloud ASR: status=%d bytes=%u body=%.*s", status,
             (unsigned)sink.length, (int)(sink.length > 200 ? 200 : sink.length),
             cloud_response);
    if (status == 200) {
        cJSON *root = cJSON_Parse(cloud_response);
        const cJSON *item =
            root != NULL ? cJSON_GetObjectItemCaseSensitive(root, "text") : NULL;
        if (cJSON_IsString(item) && item->valuestring != NULL) {
            strncpy(text, item->valuestring, text_size - 1);
            text[text_size - 1] = '\0';
            ok = true;
        }
        cJSON_Delete(root);
    }

done:
    heap_caps_free(request);
    return ok;
}

/* One-shot LLM reply (kept for the non-streaming fallback path). */
static bool cloud_chat(const char *text, char *reply, size_t reply_size)
{
    static char url[192];
    snprintf(url, sizeof(url), "%s/chat/completions", cloud_llm_base());

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return false;
    }
    cJSON_AddStringToObject(root, "model", CONFIG_COMPANION_LLM_MODEL);
    cJSON *messages = cJSON_AddArrayToObject(root, "messages");
    cJSON *system = cJSON_CreateObject();
    cJSON_AddStringToObject(system, "role", "system");
    cJSON_AddStringToObject(system, "content", CLOUD_SYSTEM_PROMPT);
    cJSON_AddItemToArray(messages, system);
    history_append(messages);
    cJSON *user = cJSON_CreateObject();
    cJSON_AddStringToObject(user, "role", "user");
    cJSON_AddStringToObject(user, "content", text);
    cJSON_AddItemToArray(messages, user);
    cJSON_AddNumberToObject(root, "max_tokens", 200);
    cJSON_AddNumberToObject(root, "temperature", 0.7);
    /* Voice needs the answer now: Qwen3-style models otherwise spend hundreds
     * of reasoning tokens first (measured 9.4 s -> 1.0 s on Qwen3-8B). */
    cJSON_AddBoolToObject(root, "enable_thinking", false);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) {
        return false;
    }

    esp_http_client_handle_t client = NULL;
    bool ok = false;
    if (!cloud_open(&client, url, cloud_llm_key(), "application/json",
                    (int)strlen(body))) {
        free(body);
        return false;
    }
    if (esp_http_client_write(client, body, (int)strlen(body)) ==
        (int)strlen(body)) {
        const int length = cloud_read_body(client, cloud_response,
                                           sizeof(cloud_response));
        const int status = esp_http_client_get_status_code(client);
        ESP_LOGI(TAG, "Cloud LLM: status=%d bytes=%d", status, length);
        if (status == 200) {
            cJSON *parsed = cJSON_Parse(cloud_response);
            const cJSON *choices =
                parsed != NULL
                    ? cJSON_GetObjectItemCaseSensitive(parsed, "choices") : NULL;
            const cJSON *first = cJSON_GetArrayItem(choices, 0);
            const cJSON *message =
                first != NULL ? cJSON_GetObjectItemCaseSensitive(first, "message")
                              : NULL;
            const cJSON *content =
                message != NULL
                    ? cJSON_GetObjectItemCaseSensitive(message, "content") : NULL;
            if (cJSON_IsString(content) && content->valuestring != NULL) {
                strncpy(reply, content->valuestring, reply_size - 1);
                reply[reply_size - 1] = '\0';
                ok = true;
            }
            cJSON_Delete(parsed);
        } else {
            ESP_LOGW(TAG, "Cloud LLM body=%.*s", length > 200 ? 200 : length,
                     cloud_response);
        }
    }
    free(body);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return ok;
}

/* Stream 16 kHz PCM straight from the TTS endpoint into the speaker. */

/* Pull up to `cap` samples out of the HTTP response, keeping the odd byte that
 * straddles a TLS record. Returns samples written, 0 at end of stream, -1 on
 * error. */
static int tts_read_samples(esp_http_client_handle_t client, uint8_t *raw,
                            size_t *pending_bytes, int16_t *dst, size_t cap)
{
    while (*pending_bytes < sizeof(int16_t)) {
        const int read = esp_http_client_read(client, (char *)raw + *pending_bytes,
                                              (int)(1024 - *pending_bytes));
        if (read < 0) {
            return -1;
        }
        if (read == 0) {
            if (esp_http_client_is_complete_data_received(client)) {
                return 0;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        *pending_bytes += (size_t)read;
    }
    size_t n = *pending_bytes / sizeof(int16_t);
    if (n > cap) {
        n = cap;
    }
    memcpy(dst, raw, n * sizeof(int16_t));
    memmove(raw, raw + n * sizeof(int16_t), *pending_bytes - n * sizeof(int16_t));
    *pending_bytes -= n * sizeof(int16_t);
    return (int)n;
}

static void tts_scale(int16_t *samples, size_t n, uint32_t gain_q8)
{
    for (size_t i = 0; i < n; ++i) {
        int32_t v = ((int32_t)samples[i] * (int32_t)gain_q8) >> 8;
        if (v > 32767) {
            v = 32767;
        } else if (v < -32768) {
            v = -32768;
        }
        samples[i] = (int16_t)v;
    }
}

/* TTS arrives as a push stream from ka_post, so the prebuffer / gain / play
 * logic lives in a callback instead of a read loop. */
typedef struct {
    ka_conn_t *conn;
    int16_t *stage;       /* TTS_PREBUFFER_SAMPLES + 512 */
    size_t staged;
    uint8_t raw[1024];
    size_t raw_pending;
    uint32_t gain_q8;
    uint32_t played;
    bool started;
    bool want_lead;
} tts_stream_t;

static int16_t tts_lead[MIC_SAMPLE_RATE * 100 / 1000];
static int16_t tts_tail[MIC_SAMPLE_RATE * 120 / 1000];

/* Applies the measured gain to the staged prebuffer and starts the speaker. */
static void tts_stream_start(tts_stream_t *s)
{
    size_t first = 0;
    while (first + 1 < s->staged && abs((int)s->stage[first]) < 200) {
        first++;
    }
    uint32_t peak = 0;
    for (size_t i = first; i < s->staged; ++i) {
        const uint32_t v = (uint32_t)abs((int)s->stage[i]);
        if (v > peak) {
            peak = v;
        }
    }
    uint32_t gain_q8 = peak ? (uint32_t)((TTS_TARGET_PEAK << 8) / peak) : 256u;
    if (gain_q8 < 256u) {
        gain_q8 = 256u;
    } else if (gain_q8 > 2048u) {
        gain_q8 = 2048u;
    }
    s->gain_q8 = gain_q8;

    const size_t head = s->staged - first;
    tts_scale(s->stage + first, head, gain_q8);
    const size_t fade_in = head < 160 ? head : 160;
    for (size_t i = 0; i < fade_in; ++i) {
        s->stage[first + i] =
            (int16_t)((int32_t)s->stage[first + i] * (int32_t)i / (int32_t)fade_in);
    }
    if (s->want_lead) {
        speaker_write_mono(tts_lead, sizeof(tts_lead) / sizeof(tts_lead[0]));
    }
    speaker_write_mono(s->stage + first, head);
    s->played += (uint32_t)head;
    s->started = true;
    ESP_LOGI(TAG, "Cloud TTS first audio: prebuffer %u samples, gain x%.2f",
             (unsigned)s->staged, (double)gain_q8 / 256.0);
}

static void tts_feed(tts_stream_t *s, const int16_t *samples, size_t count)
{
    if (!s->started) {
        const size_t room = TTS_PREBUFFER_SAMPLES + 512u - s->staged;
        size_t take = count < room ? count : room;
        memcpy(s->stage + s->staged, samples, take * sizeof(int16_t));
        s->staged += take;
        if (s->staged >= TTS_PREBUFFER_SAMPLES) {
            tts_stream_start(s);
        }
        samples += take;
        count -= take;
        if (count == 0) {
            return;
        }
    }
    tts_scale(samples, count, s->gain_q8);
    speaker_write_mono(samples, count);
    s->played += (uint32_t)count;
}

static bool tts_chunk_cb(const uint8_t *data, size_t length, void *ctx)
{
    tts_stream_t *s = (tts_stream_t *)ctx;
    if (s->conn->status != 200 || speak_abort) {
        return false;
    }
    size_t offset = 0;
    while (offset < length) {
        const size_t room = sizeof(s->raw) - s->raw_pending;
        const size_t take =
            (length - offset) < room ? (length - offset) : room;
        memcpy(s->raw + s->raw_pending, data + offset, take);
        s->raw_pending += take;
        offset += take;

        size_t pairs = s->raw_pending / 2u;
        if (pairs > 512u) {
            pairs = 512u;
        }
        if (pairs > 0) {
            static int16_t samples[512];
            for (size_t i = 0; i < pairs; ++i) {
                samples[i] = (int16_t)((uint16_t)s->raw[2u * i] |
                                       ((uint16_t)s->raw[2u * i + 1u] << 8));
            }
            tts_feed(s, samples, pairs);
            const size_t consumed = pairs * 2u;
            memmove(s->raw, s->raw + consumed, s->raw_pending - consumed);
            s->raw_pending -= consumed;
        }
    }
    return true;
}

static bool cloud_tts(const char *text, bool last_sentence)
{
    static char url[192];
    snprintf(url, sizeof(url), "%s/audio/speech", cloud_voice_base());

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return false;
    }
    cJSON_AddStringToObject(root, "model", CONFIG_COMPANION_TTS_MODEL);
    cJSON_AddStringToObject(root, "input", text);
    cJSON_AddStringToObject(root, "voice", CONFIG_COMPANION_TTS_VOICE);
    cJSON_AddStringToObject(root, "response_format", "pcm");
    cJSON_AddNumberToObject(root, "sample_rate", 16000);
    cJSON_AddNumberToObject(root, "speed",
                            (double)CONFIG_COMPANION_TTS_SPEED / 100.0);
    cJSON_AddBoolToObject(root, "stream", true);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) {
        return false;
    }

    static tts_stream_t stream;
    if (stream.stage == NULL) {
        stream.stage = heap_caps_malloc((TTS_PREBUFFER_SAMPLES + 512) * sizeof(int16_t),
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (stream.stage == NULL) {
        free(body);
        ESP_LOGW(TAG, "Cloud TTS: no PSRAM for the staging buffer");
        return false;
    }
    int16_t *stage_buffer = stream.stage;
    memset(&stream, 0, sizeof(stream));
    stream.stage = stage_buffer;
    stream.conn = cloud_conn_tts();
    stream.want_lead = !tts_skip_lead;

    char host[128];
    char prefix[96];
    int port = 443;
    bool ok = false;
    if (!cloud_endpoint(host, sizeof(host), &port, prefix, sizeof(prefix))) {
        free(body);
        ESP_LOGE(TAG, "Cloud TTS: cannot parse the base URL");
        return false;
    }

    /* The answer is about to become audible: nod and light up warm. */
    motion_set_state("说话");
    motion_note_answer();
    speaking = true;
    speak_abort = false;

    char path[160];
    snprintf(path, sizeof(path), "%s/audio/speech", prefix);
    const int status =
        ka_post(stream.conn, host, port, path, "application/json",
                CONFIG_COMPANION_CLOUD_API_KEY, body, strlen(body), tts_chunk_cb,
                &stream);
    free(body);

    if (speak_abort) {
        speaker_flush();
        speaking = false;
        ESP_LOGW(TAG, "Playback aborted: the wake word arrived while speaking");
        ui_state("在听");
        return false;
    }
    if (status != 200) {
        speaking = false;
        ESP_LOGW(TAG, "Cloud TTS: status=%d", status);
        return false;
    }
    if (!stream.started) {
        if (stream.staged == 0) {
            speaking = false;
            ESP_LOGW(TAG, "Cloud TTS: no audio in the response");
            return false;
        }
        tts_stream_start(&stream);
    }

    if (last_sentence) {
        speaker_write_mono(tts_tail, sizeof(tts_tail) / sizeof(tts_tail[0]));
        /* i2s_channel_write() returns once the samples are queued, not once
         * they are played: with 512 ms of DMA the speaker keeps talking after
         * this call. Sleep that out so the cooldown starts from real silence. */
        vTaskDelay(pdMS_TO_TICKS(SPK_DRAIN_MS));
        speaking = false;
    }

    ESP_LOGI(TAG, "Cloud TTS streamed: %u samples, prebuffer %u, gain x%.2f",
             (unsigned)stream.played, (unsigned)stream.staged,
             (double)stream.gain_q8 / 256.0);
    (void)ok;

    if (last_sentence) {
        last_playback_end_us = esp_timer_get_time();
        ui_state("在听");
        face_express("开心");
    }
    ESP_LOGI(TAG, "Cloud TTS played: %u samples (%.2f s)",
             (unsigned)stream.played,
             (double)stream.played / (double)MIC_SAMPLE_RATE);
    return stream.played > 0;
}

/* ---------------------------------------------------------------------------
 * Streaming turn: the LLM answer is consumed token by token and every finished
 * sentence goes to TTS immediately, so the first sound leaves the speaker while
 * the rest of the answer is still being generated.  Measured on Qwen3-8B the
 * first token lands ~0.6 s after the request, versus ~1.5 s for a full answer.
 * ------------------------------------------------------------------------- */

#define STREAM_SENTENCE_BYTES 384
#define STREAM_SOFT_FLUSH_BYTES 96   /* ~32 Chinese characters */

#define STREAM_QUEUE_MAX 4
static char stream_sentence[STREAM_SENTENCE_BYTES];
/* Sentences produced by the LLM stream wait here until the stream is closed:
 * opening a second TLS session while the LLM one is still alive ran the
 * internal heap dry (mbedtls_ssl_setup -0x7F00, measured 2026-11-24 16:43). */
static char stream_queue[STREAM_QUEUE_MAX][STREAM_SENTENCE_BYTES];
static size_t stream_queue_used;
static size_t stream_sentence_used;
static uint32_t stream_first_audio_ms;

/* Byte offset just past the first sentence terminator, or 0 when the buffer
 * does not yet hold a complete sentence. */
static size_t stream_sentence_end(const char *buffer, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        const uint8_t byte = (uint8_t)buffer[i];
        if (byte == '.' || byte == '!' || byte == '?' || byte == ';' ||
            byte == '\n') {
            return i + 1;
        }
        if (i + 2 < length) {
            const uint8_t second = (uint8_t)buffer[i + 1];
            const uint8_t third = (uint8_t)buffer[i + 2];
            if (byte == 0xE3 && second == 0x80 && third == 0x82) {
                return i + 3;                    /* 。 */
            }
            if (byte == 0xEF && second == 0xBC &&
                (third == 0x81 || third == 0x9F || third == 0x9B)) {
                return i + 3;                    /* ！ ？ ； */
            }
        }
    }
    return 0;
}

/* ---- sentence -> TTS worker ------------------------------------------
 * The LLM stream and the TTS download used to run one after the other: the
 * whole answer was generated, then joined, then sent to TTS. Doing them at
 * the same time is what makes xiaozhi feel quick - the first sentence is
 * already being synthesised while the model is still writing the rest. */
static QueueHandle_t sentence_queue;
static volatile int sentences_pending;
static volatile bool llm_stream_done;
static int sentence_index;

static void tts_worker_task(void *arg)
{
    (void)arg;
    char *text = NULL;
    while (true) {
        if (xQueueReceive(sentence_queue, &text, portMAX_DELAY) != pdTRUE ||
            text == NULL) {
            continue;
        }
        if (speak_abort) {
            ESP_LOGI(TAG, "Dropped queued sentence: the wake word interrupted");
        } else {
            const bool last = llm_stream_done &&
                              uxQueueMessagesWaiting(sentence_queue) == 0;
            tts_skip_lead = sentence_index > 0;
            cloud_tts(text, last);
            ++sentence_index;
        }
        free(text);
        if (--sentences_pending < 0) {
            sentences_pending = 0;
        }
    }
}

static void sentence_queue_start(void)
{
    if (sentence_queue == NULL) {
        sentence_queue = xQueueCreate(STREAM_QUEUE_MAX, sizeof(char *));
    }
    if (sentence_queue != NULL) {
        /* 16 KB: this task runs cloud_tts(), which reaches into ka_post() and its
 * body callback (mbedTLS + cJSON + the sample staging buffer). 8 KB
 * overflowed the moment the first sentence started playing. */
    xTaskCreate(tts_worker_task, "tts_worker", 16384, NULL, 4, NULL);
    }
}

/* ---- emotion tag ------------------------------------------------------
 * The model is asked to start every answer with <happy>/<sad>/... The tag is
 * stripped before TTS and used to drive the face and the LED ring. */
static bool emotion_pending;
static bool emotion_capture;
static char emotion_tag[24];
static size_t emotion_tag_len;

static void apply_emotion_tag(const char *tag)
{
    const char *name = NULL;
    if (strcmp(tag, "happy") == 0) name = "开心";
    else if (strcmp(tag, "sad") == 0) name = "难过";
    else if (strcmp(tag, "angry") == 0) name = "生气";
    else if (strcmp(tag, "shy") == 0) name = "害羞";
    else if (strcmp(tag, "surprise") == 0) name = "惊讶";
    else if (strcmp(tag, "think") == 0) name = "思考";
    else if (strcmp(tag, "thanks") == 0) name = "感谢";
    else if (strcmp(tag, "ask") == 0) name = "询问";
    else if (strcmp(tag, "sleepy") == 0) name = "困";
    if (name == NULL) {
        if (strcmp(tag, "neutral") != 0) {
            ESP_LOGI(TAG, "Emotion tag ignored: <%s>", tag);
        }
        return;
    }
    ESP_LOGI(TAG, "Emotion: <%s> -> %s", tag, name);
    face_express(name);
}

/* true = keep the character, false = it belongs to the emotion tag */
static bool emotion_gate(char c)
{
    if (!emotion_pending) {
        return true;
    }
    if (!emotion_capture) {
        if (c == '<') {
            emotion_capture = true;
            emotion_tag_len = 0;
            return false;
        }
        emotion_pending = false;
        return true;
    }
    if (c == '>') {
        emotion_tag[emotion_tag_len] = '\0';
        apply_emotion_tag(emotion_tag);
        emotion_pending = false;
        emotion_capture = false;
        return false;
    }
    if (emotion_tag_len + 1 >= sizeof(emotion_tag)) {
        emotion_pending = false;
        emotion_capture = false;
        emotion_tag_len = 0;
        return false;
    }
    emotion_tag[emotion_tag_len++] = c;
    return false;
}

static void stream_speak(const char *text, size_t length)
{
    /* Remember what was actually spoken (emotion tags never reach here). */
    if (length > 0 && reply_accum_used + length < sizeof(reply_accum) - 1) {
        memcpy(reply_accum + reply_accum_used, text, length);
        reply_accum_used += length;
        reply_accum[reply_accum_used] = '\0';
    }
    if (length == 0 || length >= STREAM_SENTENCE_BYTES) {
        return;
    }
    static char sentence[STREAM_SENTENCE_BYTES];
    memcpy(sentence, text, length);
    sentence[length] = '\0';

    size_t visible = 0;
    for (size_t i = 0; i < length; i++) {
        if ((uint8_t)sentence[i] > 0x20) {
            visible++;
        }
    }
    if (visible < 2) {
        return;                                  /* punctuation only */
    }
    if (stream_first_audio_ms == 0) {
        stream_first_audio_ms = 1;
    }
    char *copy = malloc(length + 1);
    if (copy == NULL) {
        return;
    }
    memcpy(copy, sentence, length + 1);
    if (sentence_queue == NULL) {
        free(copy);
        return;
    }
    ESP_LOGI(TAG, "Sentence -> TTS: %s", copy);
    ++sentences_pending;
    if (xQueueSend(sentence_queue, &copy, 0) != pdTRUE) {
        --sentences_pending;
        free(copy);
        ESP_LOGW(TAG, "Dropping sentence, speech worker busy: %s", sentence);
    }
}

/* Speak the queued sentences one at a time, so exactly one TLS session is ever
 * open. Called once the LLM stream has finished. */
static void stream_flush_queue(void)
{
    if (sentences_pending <= 0) {
        return;
    }
    ESP_LOGI(TAG, "Waiting for %d queued sentence(s) to be spoken",
             sentences_pending);
    for (int waited = 0; waited < 40000; waited += 20) {
        if (sentences_pending <= 0 || speak_abort) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (speak_abort) {
        sentences_pending = 0;
    }
}

/* Largest prefix of s[0..used) that ends on a UTF-8 character boundary.
 * 2026-11-24 17:12: the soft flush cut "一场梦" in the middle of its last
 * character, so the TTS request carried two broken bytes ("梦\xef\xbc\x9f"). */
static size_t utf8_complete_prefix(const char *s, size_t used)
{
    size_t i = 0;
    size_t last = 0;
    while (i < used) {
        const unsigned char c = (unsigned char)s[i];
        size_t need = 1;
        if ((c & 0xE0) == 0xC0) {
            need = 2;
        } else if ((c & 0xF0) == 0xE0) {
            need = 3;
        } else if ((c & 0xF8) == 0xF0) {
            need = 4;
        }
        if (i + need > used) {
            break;
        }
        i += need;
        last = i;
    }
    return last;
}

static void stream_push(const char *chunk, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        /* Drop the leading <happy>/<think>/... tag before it reaches TTS. */
        if (!emotion_gate(chunk[i])) {
            continue;
        }
        if (stream_sentence_used + 4 >= sizeof(stream_sentence)) {
            const size_t safe =
                utf8_complete_prefix(stream_sentence, stream_sentence_used);
            if (safe > 0) {
                stream_speak(stream_sentence, safe);
                memmove(stream_sentence, stream_sentence + safe,
                        stream_sentence_used - safe);
                stream_sentence_used -= safe;
            } else {
                stream_sentence_used = 0;
            }
        }
        stream_sentence[stream_sentence_used++] = chunk[i];
        const size_t end =
            stream_sentence_end(stream_sentence, stream_sentence_used);
        if (end > 0) {
            stream_speak(stream_sentence, end);
            memmove(stream_sentence, stream_sentence + end,
                    stream_sentence_used - end);
            stream_sentence_used -= end;
        } else if (stream_sentence_used >= STREAM_SOFT_FLUSH_BYTES) {
            const size_t safe =
                utf8_complete_prefix(stream_sentence, stream_sentence_used);
            if (safe > 0) {
                stream_speak(stream_sentence, safe);
                memmove(stream_sentence, stream_sentence + safe,
                        stream_sentence_used - safe);
                stream_sentence_used -= safe;
            }
        }
    }
}

/* Stream the LLM answer and speak it sentence by sentence. */
/* SSE state for the LLM stream. ka_post pushes bytes instead of letting us
 * pull them, so the line assembly lives in a callback; it is reset per turn. */
static char sse_line[1024];
static size_t sse_line_used;
static bool sse_got_token;
static bool sse_finished;
static int64_t sse_started_us;

static bool llm_sse_cb(const uint8_t *data, size_t length, void *ctx)
{
    (void)ctx;
    for (size_t i = 0; i < length; i++) {
        const char byte = (char)data[i];
        if (byte != '\n') {
            if (sse_line_used + 1 < sizeof(sse_line)) {
                sse_line[sse_line_used++] = byte;
            }
            continue;
        }
        sse_line[sse_line_used] = '\0';
        sse_line_used = 0;
        if (sse_finished) {
            continue;
        }
        if (sse_line[0] == '\0' || sse_line[0] == '\r' || sse_line[0] == ':') {
            continue;
        }
        if (strncmp(sse_line, "data:", 5) != 0) {
            continue;
        }
        const char *payload = sse_line + 5;
        while (*payload == ' ') {
            payload++;
        }
        if (strncmp(payload, "[DONE]", 6) == 0) {
            sse_finished = true;
            continue;
        }
        cJSON *event = cJSON_Parse(payload);
        if (event == NULL) {
            continue;
        }
        const cJSON *choices = cJSON_GetObjectItemCaseSensitive(event, "choices");
        const cJSON *first = cJSON_GetArrayItem(choices, 0);
        const cJSON *delta =
            first != NULL ? cJSON_GetObjectItemCaseSensitive(first, "delta") : NULL;
        const cJSON *content =
            delta != NULL ? cJSON_GetObjectItemCaseSensitive(delta, "content") : NULL;
        if (cJSON_IsString(content) && content->valuestring != NULL &&
            content->valuestring[0] != '\0') {
            if (!sse_got_token) {
                sse_got_token = true;
                ESP_LOGI(TAG, "Cloud LLM first token in %lld ms",
                         (long long)((esp_timer_get_time() - sse_started_us) / 1000));
            }
            stream_push(content->valuestring, strlen(content->valuestring));
        }
        cJSON_Delete(event);
    }
    return true;
}

static bool cloud_chat_stream(const char *text)
{
    llm_stream_done = false;
    static char url[192];
    snprintf(url, sizeof(url), "%s/chat/completions", cloud_llm_base());

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return false;
    }
    cJSON_AddStringToObject(root, "model", CONFIG_COMPANION_LLM_MODEL);
    cJSON *messages = cJSON_AddArrayToObject(root, "messages");
    cJSON *system = cJSON_CreateObject();
    cJSON_AddStringToObject(system, "role", "system");
    cJSON_AddStringToObject(system, "content", CLOUD_SYSTEM_PROMPT);
    cJSON_AddItemToArray(messages, system);
    history_append(messages);
    cJSON *user = cJSON_CreateObject();
    cJSON_AddStringToObject(user, "role", "user");
    cJSON_AddStringToObject(user, "content", text);
    cJSON_AddItemToArray(messages, user);
    cJSON_AddNumberToObject(root, "max_tokens", 200);
    cJSON_AddNumberToObject(root, "temperature", 0.7);
    cJSON_AddBoolToObject(root, "enable_thinking", false);
    cJSON_AddBoolToObject(root, "stream", true);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (body == NULL) {
        return false;
    }

    /* Start the clock before the request goes out, so the logged latency
     * covers the server round trip and generation, not just generation. */
    sse_started_us = esp_timer_get_time();
    sse_line_used = 0;
    reply_accum_used = 0;
    reply_accum[0] = '\0';
    sse_got_token = false;
    sse_finished = false;

    stream_sentence_used = 0;
    stream_first_audio_ms = 0;
    sentence_index = 0;
    emotion_pending = true;
    emotion_capture = false;
    emotion_tag_len = 0;

    char host[128];
    char prefix[96];
    int port = 443;
    if (!ka_parse_url(cloud_llm_base(), host, sizeof(host), &port, prefix,
                      sizeof(prefix))) {
        free(body);
        return false;
    }
    char path[160];
    snprintf(path, sizeof(path), "%s/chat/completions", prefix);

    const int status = ka_post(cloud_conn(), host, port, path, "application/json",
                               cloud_llm_key(), body, strlen(body), llm_sse_cb, NULL);
    free(body);
    if (status != 200) {
        ESP_LOGW(TAG, "Cloud LLM (stream): status=%d", status);
        return false;
    }
    if (!sse_finished) {
        ESP_LOGW(TAG, "Cloud LLM stream ended without [DONE]");
    }
    if (stream_sentence_used > 0) {
        stream_speak(stream_sentence, stream_sentence_used);
        stream_sentence_used = 0;
    }
    llm_stream_done = true;
    ESP_LOGI(TAG, "Cloud LLM stream done in %lld ms",
             (long long)((esp_timer_get_time() - sse_started_us) / 1000));
    return stream_first_audio_ms != 0;
}

/* Wake-word session state: opened by the ASRPRO "WAKE" event, extended by every
 * answered turn, closed after MIC_SESSION_IDLE_SECONDS of silence. */
static int64_t session_deadline_us;
static bool stop_requested;
static bool session_active;
/* True until the first turn of the session has been accepted without the name. */
static bool session_first_turn;
/* After "小诺同学别说了" the microphone stays shut until the wake name is heard
 * again. The ASRPRO fires a second WAKE for the name inside that same phrase,
 * so wakes are ignored for MIC_QUIET_WAKE_GUARD_MS first. */
static bool quiet_mode;
static int64_t wake_guard_until_us;
/* Set when CONFIG_COMPANION_ALWAYS_LISTEN keeps the mic open with no wake word. */
static bool always_listen;

/* Only answer when the sentence addresses us. The ASR writes the wake phrase
 * as 小诺 or 小鹿 ("小鹿同学，讲个笑话" was measured on 2026-11-24), so both are
 * accepted. A follow-up within 8 s of an accepted turn also counts, which keeps
 * "再讲一个" working without repeating the name. */
static int64_t last_addressed_us;
/* Follow-ups are counted from the moment our own reply finished playing, so the
 * 3-6 s the robot spends talking does not eat the window. 12 s is short enough
 * that somebody else's sentence in the room is not mistaken for a follow-up:
 * on 2026-11-24 18:31 an ambient "对他的逻辑问题，别说话。" landed 25 s later and
 * got answered. */
static int64_t last_turn_end_us;
/* A real follow-up is a short phrase ("再讲一个"). Anything longer is the room
 * talking, so it has to carry the name again. 36 bytes = 12 Chinese characters. */
#define FOLLOWUP_MAX_BYTES 96u

/* Names the ASR has produced for us so far. 小诺 was heard as 小罗 on
 * 2026-11-24 17:07 and as 小鹿 at 17:15, so every 小X同学 form is accepted.
 *
 * The search covers the whole transcript, not just the first few characters:
 * in a room with other talkers the ASR glues their words in front of ours
 * ("…然后呢。小诺同学，讲个笑话"), and a 40-byte window dropped exactly those
 * turns. The caller trims everything before the name so the LLM only sees the
 * part addressed to us. */
static const char *name_position(const char *text)
{
    static const char *const names[] = {"小诺", "小罗", "小鹿",
                                        "小洛", "小娜", "诺同学"};
    const char *best = NULL;
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        const char *hit = strstr(text, names[i]);
        if (hit != NULL && (best == NULL || hit < best)) {
            best = hit;
        }
    }
    return best;
}

static const char *name_in_text(const char *text)
{
    return name_position(text) != NULL ? text : NULL;
}

/* "我先休息了" and friends put the robot to sleep; only the name wakes it. */
static bool is_sleep_request(const char *text)
{
    static const char *const phrases[] = {"休息", "睡吧", "先睡", "晚安",
                                          "去睡", "不聊了"};
    for (size_t i = 0; i < sizeof(phrases) / sizeof(phrases[0]); ++i) {
        if (strstr(text, phrases[i]) != NULL) {
            return true;
        }
    }
    return false;
}

/* "小诺同学保持安静" is the phrase the user settled on (2026-11-24 18:46); it
 * stops the robot immediately and leaves it quiet until the name is called
 * again. The older phrasings stay as aliases so an imperfect ASR still works. */
static bool is_stop_request(const char *text)
{
    static const char *const phrases[] = {"保持安静", "别说了", "不说了", "别讲了",
                                          "闭嘴", "安静", "停一下", "停下来"};
    for (size_t i = 0; i < sizeof(phrases) / sizeof(phrases[0]); ++i) {
        if (strstr(text, phrases[i]) != NULL) {
            return true;
        }
    }
    return false;
}

/* Transcripts that are only a filler ("嗯。", "啊？") are room noise, not a
 * question: answering them produced "嗯，我在呢。" over and over on 2026-11-24. */
static bool is_just_filler(const char *text)
{
    static const char *const fillers[] = {"嗯", "啊", "哦", "呃", "哎", "唉",
                                          "呀", "哈", "嘛", "喂", "欸", "恩"};
    size_t meaningful = 0;
    for (const char *p = text; *p != '\0';) {
        const unsigned char c = (unsigned char)*p;
        if (c < 0x80) {
            if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                (c >= 'A' && c <= 'Z')) {
                ++meaningful;
            }
            ++p;
            continue;
        }
        size_t len = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : 4;
        bool matched = false;
        for (size_t i = 0; i < sizeof(fillers) / sizeof(fillers[0]); ++i) {
            if (strncmp(p, fillers[i], len) == 0 && fillers[i][len] == '\0') {
                matched = true;
                break;
            }
        }
        if (!matched) {
            return false;
        }
        ++meaningful;
        p += len;
        if (meaningful > 3) {
            return false;
        }
    }
    return meaningful > 0;
}

static bool turn_is_addressed(const char *text)
{
    const char *name = name_position(text);
    if (name != NULL) {
        ESP_LOGI(TAG, "Addressed at offset %u", (unsigned)(name - text));
        last_addressed_us = esp_timer_get_time();
        return true;
    }
    /* Inside an open session everything the wearer says is a turn: the wake
     * word only opens the session. Only quiet / sleep modes need the name. */
    if (session_active && !quiet_mode && !sleeping) {
        ESP_LOGI(TAG, "Session active: accepting without the name");
        last_addressed_us = esp_timer_get_time();
        return true;
    }
    return false;
}

/* A finished turn both arms the follow-up window and pushes the session
 * deadline back, so the robot keeps listening while the conversation lasts. */
static void mark_turn_end(void)
{
    last_turn_end_us = esp_timer_get_time();
    session_deadline_us =
        last_turn_end_us + (int64_t)MIC_SESSION_IDLE_SECONDS * 1000000;
}

static void cloud_turn(uint32_t frames)
{
    static char text[512];
    text[0] = '\0';
    if (!cloud_asr(frames, text, sizeof(text)) || text[0] == '\0') {
        face_express("疑惑");
        ESP_LOGW(TAG, "Cloud turn aborted: ASR returned nothing");
        return;
    }
    ESP_LOGI(TAG, "Cloud heard: %s", text);
    ui_line(2, text);

    /* In a busy room the ASR prepends other people's sentences to ours. Keep
     * only the part from our name onwards so the LLM is not answering their
     * conversation (that was the "答非所问" complaint on 2026-11-24). */
    {
        const char *name_at = name_position(text);
        if (name_at != NULL && name_at > text) {
            ESP_LOGI(TAG, "Trimmed %u bytes of leading context before the name",
                     (unsigned)(name_at - text));
            memmove(text, name_at, strlen(name_at) + 1);
            ui_line(2, text);
        }
    }

    if (is_just_filler(text)) {
        ESP_LOGI(TAG, "Ignored: filler only (text=\"%s\")", text);
        return;
    }

    if (is_stop_request(text)) {
        /* No spoken acknowledgement on purpose: "别说了" means silence now. The
         * ASRPRO also hears the name inside that phrase and fires a second
         * WAKE about a second later, which used to reopen the session and keep
         * recording (2026-11-24 18:31). A short guard swallows that echo. */
        /* "保持安静" gets the spoken good-bye; "别说了"/"闭嘴" stay silent
         * because the whole point of those words is to stop the talking now. */
        const bool farewell = strstr(text, "保持安静") != NULL;
        ESP_LOGI(TAG, "Stop requested (%s); staying quiet",
                 farewell ? "spoken good-bye" : "silent");
        stop_requested = true;
        quiet_mode = true;
        wake_guard_until_us =
            esp_timer_get_time() + (int64_t)MIC_QUIET_WAKE_GUARD_MS * 1000;
        ui_state("保持安静");
        if (farewell) {
            ui_line(3, MIC_FAREWELL_TEXT);
            cloud_tts(MIC_FAREWELL_TEXT, true);
            mark_turn_end();
            ui_state("保持安静");
        }
        return;
    }

    if (!sleeping && is_sleep_request(text)) {
        sleeping = true;
        /* The reply below tells the user how to wake the robot again; from here
         * on only an explicit name is answered. */
        static const char rest_reply[] = "好，我先休息了，需要就叫我小诺同学。";
        ESP_LOGI(TAG, "Sleep requested; only the wake name is answered now");
        ui_state("休眠");
        ui_line(3, rest_reply);
        cloud_tts(rest_reply, true);
        mark_turn_end();
        ui_state("休眠");
        return;
    }

    if (sleeping) {
        if (name_in_text(text) == NULL) {
            ESP_LOGI(TAG, "Ignored: sleeping (text=\"%s\")", text);
            return;
        }
        sleeping = false;
        ESP_LOGI(TAG, "Wake name heard; leaving sleep mode");
        ui_state("在听");
    }

    if (session_active && session_first_turn) {
        /* The ASRPRO already heard "小诺同学" to fire WAKE, so the first
         * transcript of the session is usually just the question ("今天几号").
         * Requiring the name again rejected every opening question on
         * 2026-11-24 18:24. */
        session_first_turn = false;
        ESP_LOGI(TAG, "First turn of the session: accepting without the name");
        last_addressed_us = esp_timer_get_time();
    } else if (!turn_is_addressed(text)) {
        ESP_LOGI(TAG, "Ignored: not addressed (text=\"%s\")", text);
        return;
    }

    stream_queue_used = 0;
    if (cloud_chat_stream(text)) {
        /* The sentences are already playing; the queue drains below. */
        stream_flush_queue();
        history_push(text, reply_accum);
        mark_turn_end();
        return;
    }
    /* Fallback: whole answer, then one TTS call. */
    static char reply[768];
    reply[0] = '\0';
    if (!cloud_chat(text, reply, sizeof(reply)) || reply[0] == '\0') {
        ESP_LOGW(TAG, "Cloud turn aborted: no reply");
        return;
    }
    ESP_LOGI(TAG, "Cloud says: %s", reply);
    ui_line(3, reply);
    cloud_tts(reply, true);
    history_push(text, reply);
    mark_turn_end();
}
#endif /* CONFIG_COMPANION_PIPELINE_CLOUD */

#if CONFIG_COMPANION_PIPELINE_STREAM

/* ---------------------------------------------------------------------------
 * Streaming link (WebSocket, xiaozhi-style).
 *
 * The device no longer waits for the whole utterance before talking to the PC:
 * every 20 ms PCM chunk is pushed as a binary frame while the user is still
 * speaking. The server answers with JSON events (stt/llm/tts) interleaved with
 * raw 16 kHz 16-bit mono PCM frames, which are played as they arrive.
 * ------------------------------------------------------------------------- */

static esp_websocket_client_handle_t ws_client;
static volatile bool ws_connected;
static int16_t ws_play_buffer[MIC_VAD_FRAME_SAMPLES];
static size_t ws_play_frames;
static uint32_t ws_tx_bytes;
static uint32_t ws_rx_bytes;

static bool ws_send_text(const char *text)
{
    if (ws_client == NULL || !ws_connected) {
        return false;
    }
    const int length = (int)strlen(text);
    const int sent = esp_websocket_client_send_text(ws_client, text, length,
                                                    pdMS_TO_TICKS(1000));
    return sent == length;
}

static bool ws_send_audio(const int16_t *samples, size_t frames)
{
    if (ws_client == NULL || !ws_connected || frames == 0) {
        return false;
    }
    const size_t bytes = frames * sizeof(int16_t);
    const int sent = esp_websocket_client_send_bin(
        ws_client, (const char *)samples, (int)bytes, pdMS_TO_TICKS(2000));
    if (sent == (int)bytes) {
        ws_tx_bytes += (uint32_t)bytes;
        return true;
    }
    ESP_LOGW(TAG, "WS audio send failed: %d of %u bytes", sent,
             (unsigned)bytes);
    return false;
}

static void ws_play_flush(void)
{
    if (ws_play_frames > 0) {
        speaker_write_mono(ws_play_buffer, ws_play_frames);
        ws_play_frames = 0;
    }
}

static void ws_play_append(const uint8_t *data, size_t length)
{
    const int16_t *samples = (const int16_t *)data;
    const size_t count = length / sizeof(int16_t);
    for (size_t i = 0; i < count; ++i) {
        ws_play_buffer[ws_play_frames++] = samples[i];
        if (ws_play_frames == MIC_VAD_FRAME_SAMPLES) {
            speaker_write_mono(ws_play_buffer, ws_play_frames);
            ws_play_frames = 0;
        }
    }
}

static void ws_event_handler(void *handler_args, esp_event_base_t base,
                             int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;
    const esp_websocket_event_data_t *data =
        (const esp_websocket_event_data_t *)event_data;

    switch (event_id) {
    case WEBSOCKET_EVENT_CONNECTED:
        ws_connected = true;
        ESP_LOGI(TAG, "WebSocket connected; sending hello");
        ws_send_text("{\"type\":\"hello\",\"version\":1,"
                     "\"audio_params\":{\"format\":\"pcm\",\"sample_rate\":16000,"
                     "\"channels\":1,\"bits\":16,\"frame_duration\":20}}");
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
        ws_connected = false;
        ESP_LOGW(TAG, "WebSocket disconnected");
        break;
    case WEBSOCKET_EVENT_DATA:
        if (data == NULL || data->data_ptr == NULL || data->data_len <= 0) {
            break;
        }
        if (data->op_code == 0x02) {
            ws_rx_bytes += (uint32_t)data->data_len;
            ws_play_append((const uint8_t *)data->data_ptr,
                           (size_t)data->data_len);
        } else if (data->op_code == 0x01 || data->op_code == 0x00) {
            char line[192];
            size_t n = (size_t)data->data_len;
            if (n > sizeof(line) - 1) {
                n = sizeof(line) - 1;
            }
            memcpy(line, data->data_ptr, n);
            line[n] = '\0';
            ESP_LOGI(TAG, "WS <- %s", line);
            if (strstr(line, "\"type\":\"tts\"") != NULL &&
                strstr(line, "\"state\":\"stop\"") != NULL) {
                ws_play_flush();
            }
        }
        break;
    case WEBSOCKET_EVENT_ERROR:
        ESP_LOGE(TAG, "WebSocket transport error");
        break;
    default:
        break;
    }
}

static void ws_start(void)
{
    char uri[96];
    snprintf(uri, sizeof(uri), "ws://%s:%d/ws", CONFIG_COMPANION_WS_HOST,
             CONFIG_COMPANION_WS_PORT);

    const esp_websocket_client_config_t config = {
        .uri = uri,
        .reconnect_timeout_ms = 3000,
        .network_timeout_ms = 5000,
        .buffer_size = 2048,
        .task_stack = 6144,
    };
    ws_client = esp_websocket_client_init(&config);
    if (ws_client == NULL) {
        ESP_LOGE(TAG, "WebSocket init failed");
        return;
    }
    esp_websocket_register_events(ws_client, WEBSOCKET_EVENT_ANY,
                                  ws_event_handler, NULL);
    const esp_err_t err = esp_websocket_client_start(ws_client);
    ESP_LOGI(TAG, "WebSocket client %s -> %s",
             err == ESP_OK ? "started" : "start failed", uri);
}
#endif /* CONFIG_COMPANION_PIPELINE_STREAM */

static bool wifi_is_connected(void)
{
    if (wifi_events == NULL) {
        return false;
    }
    /* Same bit the Wi-Fi section sets on GOT_IP (WIFI_CONNECTED_BIT). */
    return (xEventGroupGetBits(wifi_events) & BIT0) != 0;
}

/* Upload the freshly captured recording as a raw WAV body to the PC server. */
static bool upload_recording(uint32_t frames)
{
    char url[96];
    snprintf(url, sizeof(url), "http://%s:%d/upload",
             CONFIG_COMPANION_SERVER_HOST, CONFIG_COMPANION_SERVER_PORT);

    const uint32_t pcm_bytes = frames * sizeof(int16_t);
    const int total_bytes = (int)(WAV_HEADER_SIZE + pcm_bytes);

    esp_http_client_config_t config = {
        .url = url,
        .timeout_ms = 15000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        ESP_LOGE(TAG, "upload: http client init failed");
        return false;
    }
    esp_http_client_set_method(client, HTTP_METHOD_POST);
    esp_http_client_set_header(client, "Content-Type", "audio/wav");

    bool ok = false;
    if (esp_http_client_open(client, total_bytes) != ESP_OK) {
        ESP_LOGE(TAG, "upload: cannot open %s", url);
        goto done;
    }

    uint8_t header[WAV_HEADER_SIZE];
    make_wav_header(header, frames);
    if (esp_http_client_write(client, (const char *)header, WAV_HEADER_SIZE) !=
        WAV_HEADER_SIZE) {
        ESP_LOGE(TAG, "upload: header write failed");
        goto done;
    }
    {
        const uint8_t *cursor = (const uint8_t *)pcm_samples;
        uint32_t remaining = pcm_bytes;
        while (remaining > 0) {
            const uint32_t chunk = remaining < 2048u ? remaining : 2048u;
            const int written =
                esp_http_client_write(client, (const char *)cursor, (int)chunk);
            if (written != (int)chunk) {
                ESP_LOGE(TAG, "upload: PCM write failed at %u bytes left",
                         (unsigned)remaining);
                goto done;
            }
            cursor += chunk;
            remaining -= chunk;
        }
    }

    esp_http_client_fetch_headers(client);
    char body[128] = {0};
    const int read = esp_http_client_read(client, body, sizeof(body) - 1);
    ESP_LOGI(TAG, "Recording uploaded: %d bytes -> status=%d body=\"%.*s\"",
             total_bytes, esp_http_client_get_status_code(client),
             read > 0 ? read : 0, body);
    ok = esp_http_client_get_status_code(client) == 200;

done:
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    return ok;
}

static bool write_wav_stream(uint32_t frames)
{
    uint8_t header[WAV_HEADER_SIZE];
    make_wav_header(header, frames);

    printf("\nWAV_BEGIN:%u\n", (unsigned)(WAV_HEADER_SIZE + frames * sizeof(int16_t)));
    fflush(stdout);

    if (fwrite(header, 1, sizeof(header), stdout) != sizeof(header)) {
        return false;
    }

    const uint8_t *pcm_bytes = (const uint8_t *)pcm_samples;
    size_t remaining = frames * sizeof(int16_t);
    while (remaining > 0) {
        const size_t chunk = (remaining < WAV_STREAM_CHUNK_BYTES)
            ? remaining
            : WAV_STREAM_CHUNK_BYTES;
        if (fwrite(pcm_bytes, 1, chunk, stdout) != chunk) {
            return false;
        }
        pcm_bytes += chunk;
        remaining -= chunk;
    }

    fflush(stdout);
    printf("\nWAV_END\n");
    fflush(stdout);
    return true;
}

static bool record_wav(void)
{
    pcm_samples = heap_caps_malloc(
        MIC_MAX_FRAMES * sizeof(*pcm_samples), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (pcm_samples == NULL) {
        ESP_LOGE(TAG, "Failed to allocate %u bytes from PSRAM",
                 (unsigned)(MIC_MAX_FRAMES * sizeof(*pcm_samples)));
        return false;
    }

    /* Start every recording from a clean high-pass state. */
    hp_state_in = 0;
    hp_state_out = 0;

    i2s_chan_handle_t rx_channel;
    const i2s_chan_config_t channel_config = I2S_CHANNEL_DEFAULT_CONFIG(
        MIC_I2S_PORT, I2S_ROLE_MASTER);
    ESP_ERROR_CHECK(i2s_new_channel(&channel_config, NULL, &rx_channel));

    const i2s_std_config_t standard_config = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MIC_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = MIC_BCLK_GPIO,
            .ws = MIC_WS_GPIO,
            .dout = I2S_GPIO_UNUSED,
            .din = MIC_DATA_GPIO,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx_channel, &standard_config));
    ESP_ERROR_CHECK(i2s_channel_enable(rx_channel));
    if (last_playback_end_us != 0) {
        const int64_t since_us = esp_timer_get_time() - last_playback_end_us;
        if (since_us >= 0 && since_us < MIC_POST_PLAY_COOLDOWN_US) {
            const int64_t wait_ms =
                (MIC_POST_PLAY_COOLDOWN_US - since_us) / 1000 + 1;
            ESP_LOGI(TAG, "Post-playback cooldown: muting %lld ms", wait_ms);
            vTaskDelay(pdMS_TO_TICKS(wait_ms));
        }
    }

    ui_state(sleeping ? "休眠" : "在听");
    ESP_LOGI(TAG, "Recording up to %d seconds: I2S GPIO%d/%d/%d at %d Hz",
             MIC_MAX_RECORD_SECONDS, MIC_BCLK_GPIO, MIC_WS_GPIO, MIC_DATA_GPIO,
             MIC_SAMPLE_RATE);

    uint32_t captured_frames = 0;
    uint32_t clipped_samples = 0;
    uint32_t gain_q8 = MIC_DSP_MIN_GAIN_Q8;
    uint32_t gain_min_q8 = MIC_DSP_MAX_GAIN_Q8;
    uint32_t gain_max_q8 = MIC_DSP_MIN_GAIN_Q8;
    uint32_t limited_samples = 0;
    uint32_t vad_block_count = 0;
    uint32_t vad_frame_samples = 0;
    uint32_t speech_frames = 0;
    uint32_t silence_frames = 0;
    uint32_t vad_voiced_blocks = 0;
    uint64_t vad_energy = 0;
    bool speech_started = false;
    uint32_t first_voiced_frame = 0;
    uint32_t last_voiced_frame = 0;
    bool voiced_seen = false;
    bool silence_stop = false;
    bool no_speech_abort = false;
    uint32_t vad_noise_rms = 0;
    uint32_t vad_min_rms = 0xFFFFFFFFu;
    uint32_t vad_start_rms = MIC_VAD_START_RMS_MIN;
    uint32_t vad_keep_rms = MIC_VAD_KEEP_RMS_MIN;
    uint64_t vad_threshold_energy = 0;
    uint64_t vad_keep_threshold_energy = 0;

    while (captured_frames < MIC_MAX_FRAMES && !silence_stop &&
           !no_speech_abort) {
        size_t bytes_read = 0;
        const esp_err_t err = i2s_channel_read(
            rx_channel, i2s_samples, sizeof(i2s_samples), &bytes_read, 1000);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "I2S read failed: %s", esp_err_to_name(err));
            i2s_channel_disable(rx_channel);
            i2s_del_channel(rx_channel);
            heap_caps_free(pcm_samples);
            pcm_samples = NULL;
            return false;
        }

        const size_t frames_read = bytes_read / (sizeof(int32_t) * 2);

        /*
         * Pass 1: high-pass the chunk and measure it. The gain comes from the
         * chunk RMS (so speech lands near the target level regardless of
         * distance), is clamped, and is smoothed over ~4 chunks (64 ms).
         */
        uint64_t chunk_energy = 0;
        for (size_t frame = 0; frame < frames_read; ++frame) {
            const int32_t high_passed = high_pass(i2s_samples[frame * 2] >> 16);
            hp_samples[frame] = high_passed;
            chunk_energy += (uint64_t)((int64_t)high_passed * high_passed);
        }

        uint32_t target_gain_q8 = MIC_DSP_MIN_GAIN_Q8;
        if (frames_read > 0) {
            const uint32_t chunk_rms =
                integer_sqrt((uint32_t)(chunk_energy / frames_read));
            /* Gate on RMS, not peak: the noise floor peaks close to quiet
             * speech peaks, but their RMS values are far apart. */
            if (chunk_rms >= MIC_DSP_GATE_RMS) {
                uint32_t wanted =
                    ((uint32_t)MIC_DSP_TARGET_RMS << 8) / chunk_rms;
                if (wanted < MIC_DSP_MIN_GAIN_Q8) {
                    wanted = MIC_DSP_MIN_GAIN_Q8;
                } else if (wanted > MIC_DSP_MAX_GAIN_Q8) {
                    wanted = MIC_DSP_MAX_GAIN_Q8;
                }
                target_gain_q8 = wanted;
            }
        }
        const uint32_t previous_gain_q8 = gain_q8;
        gain_q8 = (gain_q8 * 3 + target_gain_q8) / 4;
        if (gain_q8 < gain_min_q8) {
            gain_min_q8 = gain_q8;
        }
        if (gain_q8 > gain_max_q8) {
            gain_max_q8 = gain_q8;
        }

        const uint32_t chunk_start = captured_frames;
        for (size_t frame = 0;
             frame < frames_read && captured_frames < MIC_MAX_FRAMES;
             ++frame) {
            const int32_t raw = hp_samples[frame];
            /* Interpolate the gain across the chunk to avoid zipper noise. */
            int32_t interpolated_q8 = (int32_t)gain_q8;
            if (frames_read > 1) {
                const int32_t delta = (int32_t)gain_q8 -
                                      (int32_t)previous_gain_q8;
                interpolated_q8 = (int32_t)previous_gain_q8 +
                                  (delta * (int32_t)frame) /
                                      (int32_t)(frames_read - 1);
            }
            const int32_t scaled =
                (int32_t)(((int64_t)raw * interpolated_q8) >> 8);
            const int16_t sample = soft_limit(scaled, &limited_samples);
            pcm_samples[captured_frames++] = sample;
            /* VAD energy uses the pre-gain sample so thresholds stay in dBFS. */
            vad_energy += (int64_t)raw * raw;
            ++vad_frame_samples;

            if (vad_frame_samples == MIC_VAD_FRAME_SAMPLES) {
                ++vad_block_count;
                const uint32_t block_rms = integer_sqrt(
                    (uint32_t)(vad_energy / MIC_VAD_FRAME_SAMPLES));
                /*
                 * Seed the floor from the quietest of the first 10 blocks
                 * (200 ms) instead of the first block: right after the wake
                 * word the first block is usually speech, which used to pin the
                 * estimate high (measured 2026-11-22 21:54: noise=200 ->
                 * start_rms clamped to 100, i.e. the old fixed threshold).
                 */
                /*
                 * Seed from settled blocks only. Blocks 1..SETTLE carry the
                 * I2S startup transient; seeding from them pinned the floor at
                 * 16 while the real room floor was 10, so at 1.5-2 m distant
                 * speech (RMS 25-32) never crossed the threshold (measured
                 * 2026-11-22 22:11).
                 */
                if (vad_block_count > MIC_VAD_SETTLE_BLOCKS) {
                    if (block_rms < vad_min_rms) {
                        vad_min_rms = block_rms;
                    }
                    if (vad_noise_rms == 0) {
                        vad_noise_rms = MIC_VAD_NOISE_SEED_RMS;
                    }
                    if (vad_block_count <=
                        MIC_VAD_SETTLE_BLOCKS + MIC_VAD_NOISE_SEED_BLOCKS) {
                        vad_noise_rms = vad_min_rms < 1 ? 1u : vad_min_rms;
                    }
                }
                uint32_t start_rms = (vad_noise_rms * MIC_VAD_START_MULT_NUM) /
                                     MIC_VAD_START_MULT_DEN;
                if (start_rms < MIC_VAD_START_RMS_MIN) {
                    start_rms = MIC_VAD_START_RMS_MIN;
                } else if (start_rms > MIC_VAD_RMS_THRESHOLD) {
                    start_rms = MIC_VAD_RMS_THRESHOLD;
                }
                uint32_t keep_rms = (vad_noise_rms * MIC_VAD_KEEP_MULT_NUM) /
                                    MIC_VAD_KEEP_MULT_DEN;
                if (keep_rms < MIC_VAD_KEEP_RMS_MIN) {
                    keep_rms = MIC_VAD_KEEP_RMS_MIN;
                } else if (keep_rms > start_rms) {
                    keep_rms = start_rms;
                }
                vad_start_rms = start_rms;
                vad_keep_rms = keep_rms;
                vad_threshold_energy =
                    (uint64_t)start_rms * start_rms * MIC_VAD_FRAME_SAMPLES;
                vad_keep_threshold_energy =
                    (uint64_t)keep_rms * keep_rms * MIC_VAD_FRAME_SAMPLES;
                /* Ignore the I2S startup transient: only blocks after the
                 * settle window may start or sustain a turn. */
                const bool settled = vad_block_count > MIC_VAD_SETTLE_BLOCKS;
                const bool above_threshold =
                    settled && vad_energy >= (speech_started
                                                  ? vad_keep_threshold_energy
                                                  : vad_threshold_energy);
                if (above_threshold) {
                    ++vad_voiced_blocks;
                    if (!voiced_seen) {
                        voiced_seen = true;
                        first_voiced_frame =
                            captured_frames - MIC_VAD_FRAME_SAMPLES;
                    }
                    last_voiced_frame = captured_frames;
                }
                if (!speech_started && settled) {
                    /* Everything before the first voiced block is noise by
                     * definition, so the floor learns from it all. The old
                     * "only below-threshold blocks" rule could never learn a
                     * steady hum sitting right at the threshold, which left the
                     * floor at 4 and the start threshold at 40 (2026-11-22
                     * 22:07: every turn ran 15 s on a 520k-energy hum). React
                     * faster downwards than upwards. */
                    const int32_t delta =
                        (int32_t)block_rms - (int32_t)vad_noise_rms;
                    const uint32_t shift =
                        delta < 0 ? MIC_VAD_NOISE_DOWN_SHIFT
                                  : MIC_VAD_NOISE_SHIFT;
                    int32_t step = delta / (int32_t)(1u << shift);
                    if (step == 0 && delta != 0) {
                        step = delta > 0 ? 1 : -1;
                    }
                    int32_t updated = (int32_t)vad_noise_rms + step;
                    if (updated < 1) {
                        updated = 1;
                    } else if (updated > MIC_VAD_NOISE_MAX) {
                        updated = MIC_VAD_NOISE_MAX;
                    }
                    vad_noise_rms = (uint32_t)updated;
                }

                uint64_t stored_block_energy = 0;
                const uint32_t block_start =
                    captured_frames - MIC_VAD_FRAME_SAMPLES;
                for (uint32_t i = block_start; i < captured_frames; ++i) {
                    stored_block_energy +=
                        (int64_t)pcm_samples[i] * pcm_samples[i];
                }
                if (!speech_started) {
                    speech_frames = above_threshold ? speech_frames + 1 : 0;
                    if (speech_frames >= MIC_VAD_START_FRAMES) {
                        speech_started = true;
                        ui_state("在听");
        ESP_LOGI(TAG, "Speech detected; silence timeout is %d ms",
                                 MIC_SILENCE_DURATION_MS);
                    }
                } else {
                    silence_frames = above_threshold ? 0 : silence_frames + 1;
                    if (vad_block_count % 25 == 0 ||
                        silence_frames == 1 ||
                        silence_frames == MIC_SILENCE_FRAME_COUNT) {
                        ESP_LOGI(TAG,
                                 "VAD block=%u energy=%llu pcmE=%llu threshold=%llu keep=%llu silence=%u noise=%u start_rms=%u keep_rms=%u",
                                 (unsigned)vad_block_count,
                                 (unsigned long long)vad_energy,
                                 (unsigned long long)stored_block_energy,
                                 (unsigned long long)vad_threshold_energy,
                                 (unsigned long long)vad_keep_threshold_energy,
                                 (unsigned)silence_frames,
                                 (unsigned)vad_noise_rms,
                                 (unsigned)vad_start_rms,
                                 (unsigned)vad_keep_rms);
                    }
                    if (silence_frames >= MIC_SILENCE_FRAME_COUNT) {
                        silence_stop = true;
                        break;
                    }
                }
                const uint32_t no_speech_limit =
                    always_listen
                        ? (uint32_t)MIC_SAMPLE_RATE *
                              MIC_ALWAYS_LISTEN_WAIT_SECONDS
                        : (uint32_t)MIC_VAD_NO_SPEECH_ABORT_FRAMES;
                if (!speech_started && captured_frames >= no_speech_limit) {
                    /* Nothing above the floor for the whole window: give up
                     * instead of uploading a recording of room noise. A waiting
                     * session repeats this every few seconds, so only log it
                     * once per 10 s (the 300 s log was unreadable otherwise). */
                    static int64_t last_no_speech_log_us;
                    const int64_t now_us = esp_timer_get_time();
                    no_speech_abort = true;
                    if (now_us - last_no_speech_log_us >= 10LL * 1000 * 1000) {
                        last_no_speech_log_us = now_us;
                        ESP_LOGI(TAG,
                                 "No speech within %u ms (noise=%u start_rms=%u); waiting for the next attempt",
                                 (unsigned)(no_speech_limit * 1000u /
                                            MIC_SAMPLE_RATE),
                                 (unsigned)vad_noise_rms,
                                 (unsigned)vad_start_rms);
                    }
                    break;
                }
                vad_frame_samples = 0;
                vad_energy = 0;
            }
        }

        /* Push this chunk upstream immediately: the server starts working
         * while the user is still talking (no file round trip). */
#if CONFIG_COMPANION_PIPELINE_STREAM
        if (ws_connected && captured_frames > chunk_start) {
            ws_send_audio(&pcm_samples[chunk_start],
                          captured_frames - chunk_start);
        }
#else
        (void)chunk_start;
#endif
    }

    ESP_ERROR_CHECK(i2s_channel_disable(rx_channel));
    ESP_ERROR_CHECK(i2s_del_channel(rx_channel));
    if (captured_frames >= MIC_VAD_FRAME_SAMPLES) {
        uint64_t final_block_energy = 0;
        const uint32_t block_start = captured_frames - MIC_VAD_FRAME_SAMPLES;
        for (uint32_t i = block_start; i < captured_frames; ++i) {
            final_block_energy +=
                (int64_t)pcm_samples[i] * pcm_samples[i];
        }
        ESP_LOGI(TAG, "Final stored PCM block energy=%llu",
                 (unsigned long long)final_block_energy);
    }
    if (silence_stop) {
        ESP_LOGI(TAG, "Silence detected; stopping after %u frames",
                 (unsigned)captured_frames);
    } else if (captured_frames == MIC_MAX_FRAMES) {
        ESP_LOGI(TAG, "Maximum recording duration reached");
    } else if (no_speech_abort) {
        ESP_LOGI(TAG, "No speech detected before recording stopped");
        if (!always_listen && !session_active) {
            /* Audible hint so the user knows the device heard the wake word
             * but not the sentence (otherwise this looks like "it said
             * nothing"). Always-listen mode and an open session stay silent:
             * the session keeps waiting for MIC_SESSION_IDLE_SECONDS and a
             * beep every few seconds would be noise, not feedback. */
            speaker_play_tone(600, 90, 4000);
            vTaskDelay(pdMS_TO_TICKS(80));
            speaker_play_tone(600, 90, 4000);
        }
    } else if (!speech_started) {
        ESP_LOGI(TAG, "No speech detected before recording stopped");
    }
    /* Upload only the spoken region: the recording starts ~350 ms after the
     * wake word and ends with a 600 ms silence tail, so trimming saves roughly
     * a third of the payload (and of the TLS upload time). The leading margin
     * is deliberately generous: with 50 ms the soft onset of "今天" fell
     * outside the window and the ASR returned "天上班被领导骂了" (2026-12-07). */
    if (speech_started && voiced_seen && last_voiced_frame > first_voiced_frame) {
        const uint32_t lead_margin = MIC_SAMPLE_RATE / 4;   /* 250 ms */
        const uint32_t tail_margin = MIC_SAMPLE_RATE / 10;  /* 100 ms */
        const uint32_t start =
            first_voiced_frame > lead_margin ? first_voiced_frame - lead_margin
                                             : 0u;
        uint32_t end = last_voiced_frame + tail_margin;
        if (end > captured_frames) {
            end = captured_frames;
        }
        if (start < end) {
            const uint32_t kept = end - start;
            memmove(pcm_samples, pcm_samples + start,
                    (size_t)kept * sizeof(int16_t));
            ESP_LOGI(TAG, "Trimmed audio: dropped %u leading + %u trailing frames",
                     (unsigned)start, (unsigned)(captured_frames - end));
            captured_frames = kept;
        }
    }

    ui_state("思考中");
    ESP_LOGI(TAG, "Capture complete: frames=%u, PCM bytes=%u",
             (unsigned)captured_frames,
             (unsigned)(captured_frames * sizeof(int16_t)));
    ESP_LOGI(TAG, "PCM DSP gain_q8 min=%u max=%u limited=%u hard_clipped=%u",
             (unsigned)gain_min_q8, (unsigned)gain_max_q8,
             (unsigned)limited_samples, (unsigned)clipped_samples);

    if (!no_speech_abort && vad_voiced_blocks < MIC_VAD_MIN_VOICED_BLOCKS) {
        /* A handful of voiced blocks is a door slam, a cough or our own echo,
         * not a sentence: drop it silently instead of paying for a cloud turn
         * and answering it. */
        no_speech_abort = true;
        ESP_LOGI(TAG, "Too little voiced audio (%u of %d blocks); turn skipped",
                 (unsigned)vad_voiced_blocks, (int)MIC_VAD_MIN_VOICED_BLOCKS);
    }

#if CONFIG_COMPANION_PIPELINE_CLOUD
    if (no_speech_abort) {
        ESP_LOGW(TAG, "Cloud turn skipped: no speech in the recording");
    } else {
        cloud_turn(captured_frames);
    }
#elif CONFIG_COMPANION_PIPELINE_STREAM
    if (ws_connected) {
        /* Streaming mode: the utterance is already on the server; just close
         * the listen turn and let the answer arrive as audio frames. */
        ws_send_text("{\"type\":\"listen\",\"state\":\"stop\"}");
        ESP_LOGI(TAG, "Utterance streamed: frames=%u tx_bytes=%u",
                 (unsigned)captured_frames, (unsigned)ws_tx_bytes);
    } else {
        const bool wav_sent = write_wav_stream(captured_frames);
        if (wav_sent) {
            ESP_LOGI(TAG, "WAV stream sent");
            if (wifi_is_connected()) {
                upload_recording(captured_frames);
            } else {
                ESP_LOGW(TAG, "Wi-Fi offline; recording not uploaded");
            }
        } else {
            ESP_LOGE(TAG, "Failed to stream WAV over USB serial");
        }
    }
#else
    if (!write_wav_stream(captured_frames)) {
        ESP_LOGE(TAG, "Failed to stream WAV over USB serial");
    }
#endif
    heap_caps_free(pcm_samples);
    pcm_samples = NULL;
    return true;
}

#define WIFI_CONNECTED_BIT BIT0

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    (void)arg;
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "Wi-Fi STA started, connecting to \"%s\"",
                 CONFIG_COMPANION_WIFI_SSID);
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT &&
               event_id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGW(TAG, "Wi-Fi link lost; retrying");
        esp_wifi_connect();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)event_data;
        snprintf(wifi_ip, sizeof(wifi_ip), IPSTR, IP2STR(&event->ip_info.ip));
        ESP_LOGI(TAG, "Wi-Fi connected: ip=%s", wifi_ip);
    ui_line(1, wifi_ip);
        xEventGroupSetBits(wifi_events, WIFI_CONNECTED_BIT);
    }
}

static bool wifi_start_sta(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_flash_init failed: %s", esp_err_to_name(err));
        return false;
    }

    wifi_events = xEventGroupCreate();
    if (wifi_events == NULL) {
        ESP_LOGE(TAG, "cannot allocate Wi-Fi event group");
        return false;
    }

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_config));
    ESP_ERROR_CHECK(esp_event_handler_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));

    wifi_config_t wifi_config = {0};
    snprintf((char *)wifi_config.sta.ssid, sizeof(wifi_config.sta.ssid), "%s",
             CONFIG_COMPANION_WIFI_SSID);
    snprintf((char *)wifi_config.sta.password,
             sizeof(wifi_config.sta.password), "%s",
             CONFIG_COMPANION_WIFI_PASSWORD);
    /* Open threshold keeps WPA/WPA2/WPA3 APs usable; the PSK still applies. */
    wifi_config.sta.threshold.authmode = WIFI_AUTH_OPEN;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
    /* Modem sleep parks the radio between beacons; measured 2026-11-22 that a
     * 100 KB ASR upload then crawled (3.9 s for a 3.1 s clip).  Voice turns are
     * short and router-side, so keep the radio awake instead. */
    esp_wifi_set_ps(WIFI_PS_NONE);

    const EventBits_t bits = xEventGroupWaitBits(
        wifi_events, WIFI_CONNECTED_BIT, pdFALSE, pdTRUE,
        pdMS_TO_TICKS(COMPANION_WIFI_CONNECT_TIMEOUT_MS));
    if ((bits & WIFI_CONNECTED_BIT) == 0) {
        ESP_LOGE(TAG, "Wi-Fi connect timeout after %d ms (ssid=\"%s\")",
                 COMPANION_WIFI_CONNECT_TIMEOUT_MS, CONFIG_COMPANION_WIFI_SSID);
        return false;
    }

    wifi_ap_record_t ap = {0};
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        ESP_LOGI(TAG, "Wi-Fi AP: ssid=\"%.32s\" rssi=%d dBm channel=%d",
                 (const char *)ap.ssid, ap.rssi, ap.primary);
    }
    return true;
}

/* Open and close one HTTPS connection to the cloud API as soon as Wi-Fi is up.
 * Measured 2026-12-07: the first turn of a session paid 7.8 s just for the TLS
 * handshake; every later turn paid 0.2 s. Warming it at boot moves that cost
 * out of the first conversation. */
static void cloud_prewarm(void)
{
    if (wifi_ip[0] == '\0') {
        return;
    }
    /* Warm the two keep-alive connections themselves, not a throwaway socket:
     * otherwise the first ASR and the first TTS request each pay ~400 ms for a
     * TLS handshake inside the turn (seen in the 2026-12-07 17:24 log). */
    char host[128];
    char prefix[96];
    int port = 443;
    if (!cloud_endpoint(host, sizeof(host), &port, prefix, sizeof(prefix))) {
        ESP_LOGE(TAG, "Cloud prewarm: cannot parse the base URL");
        return;
    }
    const int64_t started = esp_timer_get_time();
    const bool ok = ka_prewarm(cloud_conn(), host, port);
    ka_prewarm(cloud_conn_tts(), host, port);
    ESP_LOGI(TAG, "Cloud prewarm: %s after %lld ms",
             ok ? "connected" : "failed",
             (esp_timer_get_time() - started) / 1000);
}

static void prewarm_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(300));
    cloud_prewarm();
    vTaskDelete(NULL);
}

static void http_probe(void)
{
    char url[96];
    snprintf(url, sizeof(url), "http://%s:%d/ping",
             CONFIG_COMPANION_SERVER_HOST, CONFIG_COMPANION_SERVER_PORT);

    esp_http_client_config_t config = {
        .url = url,
        .timeout_ms = COMPANION_HTTP_TIMEOUT_MS,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        ESP_LOGE(TAG, "http client init failed");
        return;
    }
    if (esp_http_client_open(client, 0) != ESP_OK) {
        ESP_LOGE(TAG, "HTTP probe %s failed: cannot connect", url);
        esp_http_client_cleanup(client);
        return;
    }
    const int64_t content_length = esp_http_client_fetch_headers(client);
    char body[128] = {0};
    const int read = esp_http_client_read(client, body, sizeof(body) - 1);
    ESP_LOGI(TAG, "HTTP probe %s -> status=%d length=%d body=\"%.*s\"", url,
             esp_http_client_get_status_code(client), (int)content_length,
             read > 0 ? read : 0, body);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
}

/* One wake word opens a conversation session. It stays open while the user
 * keeps talking and closes after MIC_SESSION_IDLE_SECONDS without a turn, so
 * the room is never transcribed unless the robot was actually called. */
static void run_session(void)
{
    stop_requested = false;
    session_active = true;
    session_first_turn = true;
    session_deadline_us =
        esp_timer_get_time() + (int64_t)MIC_SESSION_IDLE_SECONDS * 1000000;
    ESP_LOGI(TAG,
             "Session open: closes after %d s without a word (say \"别说了\" to close now)",
             MIC_SESSION_IDLE_SECONDS);
    ui_state("在听");

    while (!stop_requested && esp_timer_get_time() < session_deadline_us) {
        record_wav();
        vTaskDelay(pdMS_TO_TICKS(200));
    }

    session_active = false;
    if (stop_requested) {
        ESP_LOGI(TAG,
                 "Session closed on request; microphone released, staying quiet until the name is called");
    } else {
        ESP_LOGI(TAG, "Session closed after the idle timeout; saying good-bye and parking");
        ui_state("保持安静");
        cloud_tts(MIC_FAREWELL_TEXT, true);
        quiet_mode = true;
        mark_turn_end();
    }
    if (quiet_mode) {
        ui_state("保持安静");
    } else {
        ui_state("待机");
    }
    ui_line(2, "");
}

/* Sessions run in their own task so the UART keeps being read while the robot
 * is talking; that is what makes "call its name to interrupt" possible. */
static void session_task(void *arg)
{
    (void)arg;
    while (true) {
        if (xSemaphoreTake(session_sem, portMAX_DELAY) == pdTRUE) {
            run_session();
        }
    }
}

static void process_uart_byte(uint8_t byte, uint8_t *match_length)
{
    static const char wake_token[] = "WAKE";
    if (byte == (uint8_t)wake_token[*match_length]) {
        ++(*match_length);
        if (*match_length == sizeof(wake_token) - 1) {
            *match_length = 0;
            const int64_t now_us = esp_timer_get_time();
            if (quiet_mode && now_us < wake_guard_until_us) {
                ESP_LOGI(TAG,
                         "Wake ignored: %lld ms of settle time left after \"别说了\"",
                         (long long)((wake_guard_until_us - now_us) / 1000));
                return;
            }
            if (quiet_mode) {
                quiet_mode = false;
                ESP_LOGI(TAG, "Wake name heard; leaving quiet mode");
            }
            if (speaking) {
                ESP_LOGI(TAG, "Wake word while speaking: cutting the answer short");
                speak_abort = true;
                return;
            }
            if (session_active) {
                ESP_LOGI(TAG, "Wake word ignored: the session is already open");
                return;
            }
            ESP_LOGI(TAG, "ASR wake event accepted; recording starts in %d ms",
                     MIC_WAKE_RESPONSE_DELAY_MS);
#if CONFIG_COMPANION_PIPELINE_STREAM
            ws_send_text("{\"type\":\"listen\",\"state\":\"start\"}");
#endif
            vTaskDelay(pdMS_TO_TICKS(MIC_WAKE_RESPONSE_DELAY_MS));
            if (session_sem != NULL) {
                xSemaphoreGive(session_sem);
            }
        }
    } else {
        *match_length = (byte == (uint8_t)wake_token[0]) ? 1 : 0;
    }
}

void app_main(void)
{
    // Keep binary WAV bytes unchanged on the USB Serial/JTAG console.
    esp_vfs_dev_usb_serial_jtag_set_tx_line_endings(ESP_LINE_ENDINGS_LF);
    // ...and keep host-to-device binary PCM unchanged as well. The newlib
    // default (CONFIG_NEWLIB_STDIN_LINE_ENDING_CR) makes the VFS rewrite every
    // incoming 0x0D into 0x0A, which silently corrupts audio bytes; LF mode
    // performs no translation at all.
    esp_vfs_dev_usb_serial_jtag_set_rx_line_endings(ESP_LINE_ENDINGS_LF);

    const uart_config_t uart_config = {
        .baud_rate = ASR_UART_BAUD_RATE,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    ESP_ERROR_CHECK(uart_driver_install(
        ASR_UART_NUM, UART_BUFFER_SIZE * 2, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(ASR_UART_NUM, &uart_config));
    ESP_ERROR_CHECK(uart_set_pin(ASR_UART_NUM, ASR_UART_TX_GPIO,
                                 ASR_UART_RX_GPIO, UART_PIN_NO_CHANGE,
                                 UART_PIN_NO_CHANGE));
    ESP_LOGI(TAG, "ASRPRO UART1 ready: RX=GPIO%d TX=GPIO%d baud=%d",
             ASR_UART_RX_GPIO, ASR_UART_TX_GPIO, ASR_UART_BAUD_RATE);

#if SPK_SELF_TEST_ON_BOOT
    ESP_LOGI(TAG,
             "Speaker self-test: I2S%d BCLK=GPIO%d LRCK=GPIO%d DOUT=GPIO%d",
             (int)SPK_I2S_PORT, SPK_I2S_BCLK_GPIO, SPK_I2S_LRCK_GPIO,
             SPK_I2S_DOUT_GPIO);
#endif
    speaker_build_sine_table();
    speaker_init();
    sentence_queue_start();
    motion_init();

    /* Face first: the panel is the robot's face now, not a text console. */
    if (display_init()) {
        face_init();
    }
    /* Keeps probing when the panel missed its power-on reset (shared supply on
     * the carrier board), and re-inits it after a brown-out. */
    display_watchdog_start();
#if SPK_SELF_TEST_ON_BOOT
    speaker_self_test();
#endif
    xTaskCreate(host_audio_task, "host_audio", 4096, NULL, 5, NULL);
    session_sem = xSemaphoreCreateBinary();
    xTaskCreate(session_task, "session", 12288, NULL, 4, NULL);

    if (wifi_start_sta()) {
    /* Warm DNS/TCP/TLS for the cloud API in the background. */
    xTaskCreate(prewarm_task, "prewarm", 6144, NULL, 2, NULL);
#if CONFIG_COMPANION_PIPELINE_STREAM
        ws_start();
#endif
    } else {
        ESP_LOGW(TAG, "Wi-Fi unavailable; local recording still works");
    }

#if CONFIG_COMPANION_ALWAYS_LISTEN
    /*
     * No wake word: keep the microphone open and start a turn whenever speech
     * rises above the adaptive floor. At a distance the ASRPRO wake word never
     * fires, so this is the mode that actually makes the robot usable.
     */
    always_listen = true;
    ESP_LOGI(TAG, "Always-listen mode: speak and the turn starts by itself");
    while (true) {
        record_wav();
        /* Let the room echo of our own reply die before listening again,
         * otherwise the speaker output wakes the next turn. */
        vTaskDelay(pdMS_TO_TICKS(500));
    }
#else
    uint8_t buffer[UART_BUFFER_SIZE];
    uint8_t wake_match_length = 0;
    while (true) {
        const int length = uart_read_bytes(
            ASR_UART_NUM, buffer, sizeof(buffer), pdMS_TO_TICKS(1000));
        if (length > 0) {
            ESP_LOG_BUFFER_HEX(TAG, buffer, length);
        }
        for (int i = 0; i < length; ++i) {
            process_uart_byte(buffer[i], &wake_match_length);
        }
    }
#endif
}
