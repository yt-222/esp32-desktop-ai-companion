#include "wifi_board.h"
#include "codecs/no_audio_codec.h"
#include "display/oled_display.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "led/companion_strip.h"
#include "motion/companion_motion.h"
#include "assets/lang_config.h"

#include <esp_log.h>
#include <driver/i2c_master.h>
#include <driver/uart.h>
#include <esp_lcd_panel_ops.h>
#include "esp_lcd_panel_interface.h"
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_panel_sh1106.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_timer.h>
#include <cstring>

#define TAG "CompanionS3"

// 唤醒词由外挂的 ASRPRO 负责（"小诺同学"），固件这边不需要 WakeNet。
// ASRPRO 命中后从 UART 发一帧 "WAKE"，我们收到就等价于按一下 BOOT 键。

// ---------------------------------------------------------------- diff panel
// SH1106 没有硬件双缓冲：LVGL 每秒十几次整屏刷新，100 kHz I2C 下一次整屏要 ~110 ms，
// 于是屏幕上能看见一道一道地"刷"。这里在 panel 外面套一层：只有内容真的变了才写那一页，
// 画面静止时 I2C 上完全不发数据，屏幕自然稳定。
namespace {

constexpr int kPageBytes = DISPLAY_WIDTH;  // 128 bytes per page

struct DiffPanel {
    esp_lcd_panel_t base;
    esp_lcd_panel_handle_t real;
    esp_lcd_panel_io_handle_t io;
    uint8_t shadow[DISPLAY_WIDTH * DISPLAY_HEIGHT / 8];
    bool valid;
};

DiffPanel g_diff_panel;

esp_err_t diff_draw_bitmap(esp_lcd_panel_t *panel, int x_start, int y_start, int x_end, int y_end,
                           const void *color_data)
{
    auto *self = reinterpret_cast<DiffPanel *>(panel);
    if (x_start < 0 || x_end > DISPLAY_WIDTH || y_start < 0 || y_end > DISPLAY_HEIGHT ||
        x_start >= x_end || y_start >= y_end || (y_start % 8) != 0 || (y_end % 8) != 0) {
        return esp_lcd_panel_draw_bitmap(self->real, x_start, y_start, x_end, y_end, color_data);
    }

    const int width = x_end - x_start;
    const auto *src = static_cast<const uint8_t *>(color_data);

    for (int page = y_start / 8; page < y_end / 8; ++page) {
        const uint8_t *row = src + (page - y_start / 8) * width;
        uint8_t *dst = self->shadow + page * kPageBytes + x_start;
        if (self->valid && memcmp(dst, row, width) == 0) {
            continue;  // 这一页没变，不写
        }
        int col = x_start + 2;  // SH1106 的 132 列 RAM，列偏移 2
        esp_lcd_panel_io_tx_param(self->io, 0xB0 | page, nullptr, 0);
        esp_lcd_panel_io_tx_param(self->io, 0x00 | (col & 0x0F), nullptr, 0);
        esp_lcd_panel_io_tx_param(self->io, 0x10 | ((col >> 4) & 0x0F), nullptr, 0);
        esp_err_t err = esp_lcd_panel_io_tx_color(self->io, -1, row, width);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "page %d write failed: %s", page, esp_err_to_name(err));
            self->valid = false;  // 下一次强制全写
            return err;
        }
        memcpy(dst, row, width);
    }
    self->valid = true;
    return ESP_OK;
}

esp_err_t diff_forward_init(esp_lcd_panel_t *panel) { return esp_lcd_panel_init(reinterpret_cast<DiffPanel *>(panel)->real); }
esp_err_t diff_forward_reset(esp_lcd_panel_t *panel) { return esp_lcd_panel_reset(reinterpret_cast<DiffPanel *>(panel)->real); }
esp_err_t diff_forward_del(esp_lcd_panel_t *panel) { return ESP_OK; }
esp_err_t diff_forward_invert(esp_lcd_panel_t *panel, bool v) { return esp_lcd_panel_invert_color(reinterpret_cast<DiffPanel *>(panel)->real, v); }
esp_err_t diff_forward_mirror(esp_lcd_panel_t *panel, bool mx, bool my) { return esp_lcd_panel_mirror(reinterpret_cast<DiffPanel *>(panel)->real, mx, my); }
esp_err_t diff_forward_swap(esp_lcd_panel_t *panel, bool on) { return esp_lcd_panel_swap_xy(reinterpret_cast<DiffPanel *>(panel)->real, on); }
esp_err_t diff_forward_gap(esp_lcd_panel_t *panel, int x, int y) { return esp_lcd_panel_set_gap(reinterpret_cast<DiffPanel *>(panel)->real, x, y); }
esp_err_t diff_forward_power(esp_lcd_panel_t *panel, bool off) { return esp_lcd_panel_disp_on_off(reinterpret_cast<DiffPanel *>(panel)->real, off); }

esp_lcd_panel_handle_t make_diff_panel(esp_lcd_panel_handle_t real, esp_lcd_panel_io_handle_t io)
{
    memset(&g_diff_panel, 0, sizeof(g_diff_panel));
    g_diff_panel.base.del = diff_forward_del;
    g_diff_panel.base.reset = diff_forward_reset;
    g_diff_panel.base.init = diff_forward_init;
    g_diff_panel.base.draw_bitmap = diff_draw_bitmap;
    g_diff_panel.base.invert_color = diff_forward_invert;
    g_diff_panel.base.mirror = diff_forward_mirror;
    g_diff_panel.base.swap_xy = diff_forward_swap;
    g_diff_panel.base.set_gap = diff_forward_gap;
    g_diff_panel.base.disp_on_off = diff_forward_power;
    g_diff_panel.real = real;
    g_diff_panel.io = io;
    g_diff_panel.valid = false;
    return &g_diff_panel.base;
}

}  // namespace

class CompanionS3Board : public WifiBoard {
private:
    i2c_master_bus_handle_t display_i2c_bus_ = nullptr;
    esp_lcd_panel_io_handle_t panel_io_ = nullptr;
    esp_lcd_panel_handle_t panel_ = nullptr;
    Display* display_ = nullptr;
    Button boot_button_;

    void InitializeDisplayI2c() {
        i2c_master_bus_config_t bus_config = {
            .i2c_port = (i2c_port_t)0,
            .sda_io_num = DISPLAY_SDA_PIN,
            .scl_io_num = DISPLAY_SCL_PIN,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .intr_priority = 0,
            .trans_queue_depth = 0,
            .flags = {
                .enable_internal_pullup = 1,
            },
        };
        ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &display_i2c_bus_));
    }

    void InitializeSh1106Display() {
        // 冷上电（拔电再插）时面板内部 POR / 电荷泵还没就绪，太早发初始化命令会被丢弃，
        // 表现为「一通电满屏雪花，按一下 RST 就正常」——因为第二次启动时面板早已上电稳定。
        // 这里先等电源稳定，再初始化两遍并清屏，兼容慢上电的面板。
        vTaskDelay(pdMS_TO_TICKS(350));

        esp_lcd_panel_io_i2c_config_t io_config = {
            .dev_addr = 0x3C,
            .scl_speed_hz = 100 * 1000,
            .control_phase_bytes = 1,
            .dc_bit_offset = 6,
            .lcd_cmd_bits = 8,
            .lcd_param_bits = 8,
            .on_color_trans_done = nullptr,
            .user_ctx = nullptr,
            .flags = {
                .dc_low_on_data = 0,
                .disable_control_phase = 0,
            },
        };
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_i2c(display_i2c_bus_, &io_config, &panel_io_));

        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = GPIO_NUM_NC;
        panel_config.bits_per_pixel = 1;

        esp_lcd_panel_ssd1306_config_t sh1106_config = {
            .height = static_cast<uint8_t>(DISPLAY_HEIGHT),
        };
        panel_config.vendor_config = &sh1106_config;

        ESP_LOGI(TAG, "Install SH1106 driver");
        ESP_ERROR_CHECK(esp_lcd_new_panel_sh1106(panel_io_, &panel_config, &panel_));

        ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_));

        bool inited = false;
        for (int attempt = 0; attempt < 3 && !inited; ++attempt) {
            if (esp_lcd_panel_init(panel_) == ESP_OK) {
                inited = true;
            } else {
                ESP_LOGW(TAG, "display init attempt %d failed, retrying", attempt + 1);
                vTaskDelay(pdMS_TO_TICKS(120));
            }
        }
        if (!inited) {
            ESP_LOGE(TAG, "Failed to initialize display");
            display_ = new NoDisplay();
            return;
        }

        // 慢上电的面板第一遍常常只认一半命令：停一下再发一遍，然后整屏清成黑。
        vTaskDelay(pdMS_TO_TICKS(80));
        esp_lcd_panel_init(panel_);
        static uint8_t blank_frame[DISPLAY_WIDTH * DISPLAY_HEIGHT / 8];
        for (int page = 0; page < DISPLAY_HEIGHT / 8; ++page) {
            esp_lcd_panel_io_tx_param(panel_io_, 0xB0 | page, nullptr, 0);
            esp_lcd_panel_io_tx_param(panel_io_, 0x02, nullptr, 0);  // column offset of the 132-column RAM
            esp_lcd_panel_io_tx_param(panel_io_, 0x10, nullptr, 0);
            esp_err_t err = esp_lcd_panel_io_tx_color(panel_io_, -1, blank_frame, DISPLAY_WIDTH);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "blank page %d failed: %s", page, esp_err_to_name(err));
            }
        }

        ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel_, false));
        ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_, true));

        // 套上差异刷新层：画面没变就不发 I2C，避免持续整屏刷新造成的闪烁
        panel_ = make_diff_panel(panel_, panel_io_);

        display_ = new OledDisplay(panel_io_, panel_, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                                   DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });
    }

    void InitializeAsrWake() {
        uart_config_t uart_config = {
            .baud_rate = ASR_WAKE_UART_BAUD,
            .data_bits = UART_DATA_8_BITS,
            .parity = UART_PARITY_DISABLE,
            .stop_bits = UART_STOP_BITS_1,
            .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
            .rx_flow_ctrl_thresh = 0,
            .source_clk = UART_SCLK_DEFAULT,
        };
        ESP_ERROR_CHECK(uart_driver_install(ASR_WAKE_UART_PORT, 1024, 0, 0, nullptr, 0));
        ESP_ERROR_CHECK(uart_param_config(ASR_WAKE_UART_PORT, &uart_config));
        ESP_ERROR_CHECK(uart_set_pin(ASR_WAKE_UART_PORT, ASR_WAKE_UART_TX, ASR_WAKE_UART_RX,
                                     UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

        xTaskCreate([](void*) {
            // "WAKE" 可能紧跟着上一轮尾巴重复发，做一个短冷却，避免连按两次把会话关掉。
            static const char kPattern[] = "WAKE";
            const int64_t kCooldownUs = 1500 * 1000;
            int64_t last_trigger_us = 0;
            size_t matched = 0;
            uint8_t byte = 0;
            uint32_t rx_total = 0;
            uint32_t rx_reported = 0;
            int64_t last_report_us = esp_timer_get_time();

            ESP_LOGI(TAG, "ASR UART watchdog on GPIO%d, waiting for WAKE (115200 8N1)",
                     static_cast<int>(ASR_WAKE_UART_RX));

            while (true) {
                if (uart_read_bytes(ASR_WAKE_UART_PORT, &byte, 1, pdMS_TO_TICKS(100)) != 1) {
                    int64_t now_us = esp_timer_get_time();
                    if (rx_total != 0 && now_us - last_report_us > 2000000) {
                        ESP_LOGW(TAG, "ASR UART silent after %u byte(s); check ASRPRO TX -> GPIO%d",
                                 static_cast<unsigned>(rx_total), static_cast<int>(ASR_WAKE_UART_RX));
                        rx_total = 0;
                        rx_reported = 0;
                        last_report_us = now_us;
                    }
                    continue;
                }
                rx_total++;
                int64_t now_us = esp_timer_get_time();
                if (now_us - last_report_us > 1000000) {
                    ESP_LOGI(TAG, "ASR UART rx %u byte(s) in the last second, last 0x%02x ('%c')",
                             static_cast<unsigned>(rx_total - rx_reported), byte,
                             (byte >= 0x20 && byte < 0x7f) ? static_cast<char>(byte) : '.');
                    rx_reported = rx_total;
                    last_report_us = now_us;
                }
                char c = static_cast<char>(byte);
                if (c == kPattern[matched]) {
                    if (++matched == sizeof(kPattern) - 1) {
                        matched = 0;
                        int64_t now = esp_timer_get_time();
                        if (now - last_trigger_us < kCooldownUs) {
                            ESP_LOGI(TAG, "ASR wake ignored (cooldown)");
                            continue;
                        }
                        last_trigger_us = now;
                        ESP_LOGI(TAG, "ASR wake word detected, starting a turn");
                        Application::GetInstance().ToggleChatState();
                    }
                } else {
                    matched = (c == kPattern[0]) ? 1 : 0;
                }
            }
        }, "asr_wake", 3072, nullptr, 4, nullptr);
    }

public:
    CompanionS3Board() : boot_button_(BOOT_BUTTON_GPIO) {
        InitializeDisplayI2c();
        InitializeSh1106Display();
        InitializeButtons();
        InitializeAsrWake();
        CompanionMotion::GetInstance().Init(GPIO_NUM_10, GPIO_NUM_11);
    }

    virtual AudioCodec* GetAudioCodec() override {
        static NoAudioCodecSimplex audio_codec(
            AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK, AUDIO_I2S_SPK_GPIO_LRCK, AUDIO_I2S_SPK_GPIO_DOUT,
            AUDIO_I2S_MIC_GPIO_SCK, AUDIO_I2S_MIC_GPIO_WS, AUDIO_I2S_MIC_GPIO_DIN);
        return &audio_codec;
    }

    virtual Led* GetLed() override {
        // 7 颗 WS2812B 接在 GPIO18，效果与自研固件一致（待机暖橙呼吸 / 在听绿 / 说话暖白）
        static CompanionStrip strip(GPIO_NUM_18, 7);
        return &strip;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }
};

DECLARE_BOARD(CompanionS3Board);
