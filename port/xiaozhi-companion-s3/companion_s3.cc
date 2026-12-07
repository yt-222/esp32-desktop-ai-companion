#include "wifi_board.h"
#include "codecs/no_audio_codec.h"
#include "display/oled_display.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "assets/lang_config.h"

#include <esp_log.h>
#include <driver/i2c_master.h>
#include <driver/uart.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_panel_sh1106.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_timer.h>
#include <cstring>

#define TAG "CompanionS3"

// 唤醒词由外挂的 ASRPRO 负责（"小诺同学"），固件这边不需要 WakeNet。
// ASRPRO 命中后从 UART 发一帧 "WAKE"，我们收到就等价于按一下 BOOT 键。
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
        esp_lcd_panel_io_i2c_config_t io_config = {
            .dev_addr = 0x3C,
            .scl_speed_hz = 400 * 1000,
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
        if (esp_lcd_panel_init(panel_) != ESP_OK) {
            ESP_LOGE(TAG, "Failed to initialize display");
            display_ = new NoDisplay();
            return;
        }
        ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel_, false));
        ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel_, true));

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

            while (true) {
                if (uart_read_bytes(ASR_WAKE_UART_PORT, &byte, 1, pdMS_TO_TICKS(100)) != 1) {
                    continue;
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
    }

    virtual AudioCodec* GetAudioCodec() override {
        static NoAudioCodecSimplex audio_codec(
            AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK, AUDIO_I2S_SPK_GPIO_LRCK, AUDIO_I2S_SPK_GPIO_DOUT,
            AUDIO_I2S_MIC_GPIO_SCK, AUDIO_I2S_MIC_GPIO_WS, AUDIO_I2S_MIC_GPIO_DIN);
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }
};

DECLARE_BOARD(CompanionS3Board);
