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
#include <nvs.h>
#include <nvs_flash.h>
#include <esp_system.h>
#include <lvgl.h>
#include <esp_lvgl_port.h>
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
bool g_panel_ready = false;
static int64_t s_last_probe_log_ms = -10000;

// LVGL 的 flush_ready 是靠 panel_io 的 on_color_trans_done 回调触发的。
// 只要这一帧没有真正发 I2C（面板没就绪 / 整帧没变化 / 写失败），
// 就必须补一次，否则 lv_refr 会卡在 wait_for_flushing 里空转，把 IDLE 饿死触发看门狗。
void NotifyFlushDone()
{
    lv_display_t *disp = lv_display_get_default();
    if (disp != nullptr) {
        lv_display_flush_ready(disp);
    }
}

esp_err_t diff_draw_bitmap(esp_lcd_panel_t *panel, int x_start, int y_start, int x_end, int y_end,
                           const void *color_data)
{
    auto *self = reinterpret_cast<DiffPanel *>(panel);
    if (!g_panel_ready) {
        // 面板还没应答：这一帧直接丢弃，并让影子缓冲失效，
        // 等重试任务点亮面板后由 ForceRedraw 全量重画（不能逐行 memcpy，
        // 影子缓冲是「页」布局，8 行共用同一个字节）。
        self->valid = false;
        NotifyFlushDone();
        return ESP_OK;
    }
    if (x_start < 0 || x_end > DISPLAY_WIDTH || y_start < 0 || y_end > DISPLAY_HEIGHT ||
        x_start >= x_end || y_start >= y_end || (y_start % 8) != 0 || (y_end % 8) != 0) {
        return esp_lcd_panel_draw_bitmap(self->real, x_start, y_start, x_end, y_end, color_data);
    }

    const int width = x_end - x_start;
    const auto *src = static_cast<const uint8_t *>(color_data);
    int written = 0;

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
            NotifyFlushDone();
            return err;
        }
        memcpy(dst, row, width);
        ++written;
    }
    self->valid = true;

    // 诊断：统计每秒真的写了多少页，用来区分"面板在闪"与"UI 在变"
    static uint32_t stat_frames = 0;
    static uint32_t stat_pages = 0;
    static int64_t stat_since = 0;
    ++stat_frames;
    stat_pages += written;
    int64_t now_us = esp_timer_get_time();
    if (stat_since == 0) {
        stat_since = now_us;
    } else if (now_us - stat_since > 5000000) {
        float secs = (now_us - stat_since) / 1000000.0f;
        ESP_LOGI(TAG, "display load: %.1f flush/s, %.1f pages/s", stat_frames / secs, stat_pages / secs);
        stat_frames = 0;
        stat_pages = 0;
        stat_since = now_us;
    }

    // 一页都没写时不会触发 panel IO 的 trans-done 回调，必须自己把 flush 结束信号补上。
    if (written == 0) {
        lv_display_t *disp = lv_display_get_default();
        if (disp != nullptr) {
            lv_display_flush_ready(disp);
        }
    }
    return ESP_OK;
}

esp_err_t diff_forward_init(esp_lcd_panel_t *panel) { if (!g_panel_ready) return ESP_OK; return esp_lcd_panel_init(reinterpret_cast<DiffPanel *>(panel)->real); }
esp_err_t diff_forward_reset(esp_lcd_panel_t *panel) { if (!g_panel_ready) return ESP_OK; return esp_lcd_panel_reset(reinterpret_cast<DiffPanel *>(panel)->real); }
esp_err_t diff_forward_del(esp_lcd_panel_t *panel) { return ESP_OK; }
esp_err_t diff_forward_invert(esp_lcd_panel_t *panel, bool v) { if (!g_panel_ready) return ESP_OK; return esp_lcd_panel_invert_color(reinterpret_cast<DiffPanel *>(panel)->real, v); }
esp_err_t diff_forward_mirror(esp_lcd_panel_t *panel, bool mx, bool my) { return esp_lcd_panel_mirror(reinterpret_cast<DiffPanel *>(panel)->real, mx, my); }
esp_err_t diff_forward_swap(esp_lcd_panel_t *panel, bool on) { if (!g_panel_ready) return ESP_OK; return esp_lcd_panel_swap_xy(reinterpret_cast<DiffPanel *>(panel)->real, on); }
esp_err_t diff_forward_gap(esp_lcd_panel_t *panel, int x, int y) { if (!g_panel_ready) return ESP_OK; return esp_lcd_panel_set_gap(reinterpret_cast<DiffPanel *>(panel)->real, x, y); }
esp_err_t diff_forward_power(esp_lcd_panel_t *panel, bool off) { if (!g_panel_ready) return ESP_OK; return esp_lcd_panel_disp_on_off(reinterpret_cast<DiffPanel *>(panel)->real, off); }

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


namespace {

// 开机第一帧：一张简单的脸，用来在 LVGL 起来之前就点亮屏幕
inline void fb_px(uint8_t *fb, int x, int y, bool on)
{
    if (x < 0 || x >= DISPLAY_WIDTH || y < 0 || y >= DISPLAY_HEIGHT) {
        return;
    }
    uint8_t bit = 1 << (y & 7);
    uint8_t *p = fb + (y / 8) * DISPLAY_WIDTH + x;
    if (on) {
        *p |= bit;
    } else {
        *p &= static_cast<uint8_t>(~bit);
    }
}

void fb_disc(uint8_t *fb, int cx, int cy, int r, bool on)
{
    for (int dy = -r; dy <= r; ++dy) {
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dy * dy <= r * r) {
                fb_px(fb, cx + dx, cy + dy, on);
            }
        }
    }
}

void DrawBootFace(uint8_t *fb)
{
    fb_disc(fb, 44, 28, 12, true);
    fb_disc(fb, 84, 28, 12, true);
    fb_disc(fb, 44, 30, 4, false);
    fb_disc(fb, 84, 30, 4, false);
    // 微笑：一段下弯的弧
    for (int x = 52; x <= 76; ++x) {
        int t = x - 64;
        int y = 44 + (t * t) / 26;
        fb_px(fb, x, y, true);
        fb_px(fb, x, y + 1, true);
    }
}

}  // namespace


namespace {

// 记录每次启动的复位原因和进入固件的时间点（NVS 掉电不丢），
// 用来验证“冷上电 25 秒”到底是反复重启还是别的。
struct BootRec {
    uint8_t reason;
    uint8_t pad[3];
    uint32_t ms;
};

void LogBootHistory(const char *tag)
{
    nvs_handle_t h;
    if (nvs_flash_init() != ESP_OK && nvs_flash_init() != ESP_ERR_NVS_NO_FREE_PAGES) {
        // 忽略：NVS 还没准备好的话只是没有历史可看
    }
    if (nvs_open("companion", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    BootRec recs[16];
    size_t len = sizeof(recs);
    if (nvs_get_blob(h, "boots", recs, &len) != ESP_OK) {
        len = 0;
    }
    int n = len / sizeof(BootRec);
    ESP_LOGI(tag, "boot reason=%d at %lld ms, history=%d",
             (int)esp_reset_reason(), (long long)(esp_timer_get_time() / 1000), n);
    for (int i = 0; i < n; ++i) {
        ESP_LOGI(tag, "  boot #%d reason=%d at %lu ms", i + 1, (int)recs[i].reason,
                 (unsigned long)recs[i].ms);
    }
    if (n == 16) {
        memmove(&recs[0], &recs[1], sizeof(BootRec) * 15);
        n = 15;
    }
    recs[n].reason = (uint8_t)esp_reset_reason();
    recs[n].ms = (uint32_t)(esp_timer_get_time() / 1000);
    uint32_t boot_total = 0;
    uint32_t power_total = 0;
    nvs_get_u32(h, "boot_total", &boot_total);
    nvs_get_u32(h, "power_total", &power_total);
    boot_total += 1;
    if (esp_reset_reason() == ESP_RST_POWERON) {
        power_total += 1;
    }
    nvs_set_u32(h, "boot_total", boot_total);
    nvs_set_u32(h, "power_total", power_total);
    nvs_set_blob(h, "boots", recs, sizeof(BootRec) * (n + 1));
    nvs_commit(h);
    ESP_LOGW(tag, "boot counters: total=%lu power_on=%lu", (unsigned long)boot_total,
             (unsigned long)power_total);
    nvs_close(h);
}

}  // namespace


namespace {

// 冷启动时没有串口可看：把“走到第几步、什么时候”写进 NVS，
// 下次连上 USB 就能看到上一次上电卡在哪一步。
void TraceStage(const char *tag, uint32_t stage)
{
    nvs_handle_t h;
    if (nvs_open("companion", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    uint32_t marks[20];
    size_t len = sizeof(marks);
    if (nvs_get_blob(h, "tr", marks, &len) != ESP_OK || len != sizeof(marks)) {
        for (int i = 0; i < 20; ++i) {
            marks[i] = 0xFFFFFFFF;
        }
    }
    if (stage < 10) {
        marks[stage * 2] = stage;
        marks[stage * 2 + 1] = (uint32_t)(esp_timer_get_time() / 1000);
    }
    nvs_set_blob(h, "tr", marks, sizeof(marks));
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(tag, "trace stage=%lu at %lld ms", (unsigned long)stage,
             (long long)(esp_timer_get_time() / 1000));
}

void PrintLastTrace(const char *tag)
{
    nvs_handle_t h;
    if (nvs_open("companion", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint32_t marks[20];
    size_t len = sizeof(marks);
    if (nvs_get_blob(h, "tr", marks, &len) == ESP_OK && len == sizeof(marks)) {
        for (int stage = 0; stage < 10; ++stage) {
            if (marks[stage * 2] != 0xFFFFFFFF) {
                ESP_LOGW(tag, "previous boot: stage %d at %lu ms", stage,
                         (unsigned long)marks[stage * 2 + 1]);
            }
        }
    }
    nvs_close(h);
}

}  // namespace

class CompanionS3Board : public WifiBoard {
private:
    i2c_master_bus_handle_t display_i2c_bus_ = nullptr;
    esp_lcd_panel_io_handle_t panel_io_ = nullptr;
    esp_lcd_panel_handle_t panel_ = nullptr;
    esp_lcd_panel_handle_t real_panel_ = nullptr;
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
        vTaskDelay(pdMS_TO_TICKS(120));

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
    TraceStage(TAG, 3);

        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = GPIO_NUM_NC;
        panel_config.bits_per_pixel = 1;

        esp_lcd_panel_ssd1306_config_t sh1106_config = {
            .height = static_cast<uint8_t>(DISPLAY_HEIGHT),
        };
        panel_config.vendor_config = &sh1106_config;

        ESP_LOGI(TAG, "Install SH1106 driver");
        ESP_ERROR_CHECK(esp_lcd_new_panel_sh1106(panel_io_, &panel_config, &panel_));
        real_panel_ = panel_;
    TraceStage(TAG, 5);

        // 先套差异刷新层、再创建显示对象——这两步不发 I2C 事务，
        // 所以可以在「面板还没上电」的情况下安全完成，让系统立刻跑起来。
        panel_ = make_diff_panel(real_panel_, panel_io_);
        g_diff_panel.real = nullptr;   // 点亮成功后才挂上真实面板，之前的写入全部丢弃
        display_ = new OledDisplay(panel_io_, panel_, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                                   DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);
        TraceStage(TAG, 7);

        // 面板应答才碰 I2C：esp_lcd_panel_io_i2c 的事务是无限等待的，
        // 单独电池供电的面板可能比 MCU 晚十几秒上线，早一步就会把启动卡满。
        if (PanelReady()) {
            esp_lcd_panel_reset(real_panel_);
            BringUpPanel(true);
        } else {
            ESP_LOGW(TAG, "panel offline at boot (%lld ms); retry task will bring it up later",
                     (long long)(esp_timer_get_time() / 1000));
        }
        TraceStage(TAG, 6);

        xTaskCreate([](void *arg) {
            auto *self = static_cast<CompanionS3Board *>(arg);
            // 两件事：
            //  1. 面板晚到就每 500 ms 探一次，直到它应答（最长 60 s），期间不挡启动；
            //  2. 面板早应答也可能吃进垃圾（电源没稳时 I2C 能 ACK、指令却被忽略），
            //     所以开机后几个时间点各整屏重画一次，把面板里的残影盖掉。
            static const int64_t kSettleMs[] = {2000, 5000, 10000, 20000, 40000};
            size_t next_settle = 0;
            // 启动路径已经点亮过就别再 init 一次，否则会多一次白闪
            bool brought_up = g_panel_ready;
            for (int tick = 0; tick < 120; ++tick) {
                vTaskDelay(pdMS_TO_TICKS(500));
                int64_t now_ms = esp_timer_get_time() / 1000;
                if (!brought_up && self->PanelReady()) {
                    ESP_LOGW(TAG, "panel responded at %lld ms; bringing it up", (long long)now_ms);
                    self->BringUpPanel(true);
                    g_diff_panel.valid = false;
                    self->ForceRedraw();
                    brought_up = true;
                }
                if (!brought_up) {
                    continue;
                }
                if (next_settle < sizeof(kSettleMs) / sizeof(kSettleMs[0]) &&
                    now_ms >= kSettleMs[next_settle]) {
                    g_diff_panel.valid = false;   // 丢掉“屏幕已经画过”的假设
                    self->ForceRedraw();
                    ESP_LOGW(TAG, "settle repaint #%u at %lld ms",
                             (unsigned)(next_settle + 1), (long long)now_ms);
                    next_settle++;
                }
            }
            ESP_LOGI(TAG, "display re-init passes done");
            vTaskDelete(nullptr);
        }, "panel_reinit", 6144, this, 3, nullptr);
    }

    // 面板独立电池供电，冷上电时它可能比 MCU 晚 20 s 才响应 I2C。
    // esp_lcd_panel_io_i2c 内部事务是无限等待的，直接 init 会把整个启动卡住，
    // 所以先用带超时的 probe 探一下，没就绪就跳过，交给重试任务。
    bool PanelReady() {
        esp_err_t err = i2c_master_probe(display_i2c_bus_, 0x3C, 100);
        if (err != ESP_OK && s_last_probe_log_ms + 5000 < esp_timer_get_time() / 1000) {
            s_last_probe_log_ms = esp_timer_get_time() / 1000;
            ESP_LOGW(TAG, "panel probe at %lld ms: no answer (%s)",
                     (long long)s_last_probe_log_ms, esp_err_to_name(err));
            // 前三次失败时扫一遍总线，把"线没接好/地址不对/模块没供电"区分开
            static int s_scan_budget = 3;
            if (s_scan_budget > 0) {
                --s_scan_budget;
                char found[96] = {0};
                size_t used = 0;
                for (uint8_t addr = 0x08; addr < 0x78; ++addr) {
                    if (i2c_master_probe(display_i2c_bus_, addr, 10) == ESP_OK) {
                        used += snprintf(found + used, sizeof(found) - used,
                                         used ? " 0x%02X" : "0x%02X", addr);
                        if (used >= sizeof(found) - 8) {
                            break;
                        }
                    }
                }
                ESP_LOGW(TAG, "i2c scan: %s", used ? found : "no device on the bus");
            }
        }
        return err == ESP_OK;
    }

    void BringUpPanel(bool draw_boot_face) {
        int64_t t_begin = esp_timer_get_time();
        if (!PanelReady()) {
            ESP_LOGW(TAG, "panel not responding yet at %lld ms; defer bring-up",
                     (long long)(esp_timer_get_time() / 1000));
            return;
        }
        esp_lcd_panel_reset(real_panel_);
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (esp_lcd_panel_init(real_panel_) == ESP_OK) {
                break;
            }
            ESP_LOGW(TAG, "display init attempt %d failed", attempt + 1);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        ESP_LOGW(TAG, "timing: panel_init done at %lld ms (took %lld ms)",
                 (long long)(esp_timer_get_time() / 1000),
                 (long long)((esp_timer_get_time() - t_begin) / 1000));
        // 新模块是深圳亿阳 G1030OLEDMK-4P-W（规格书 p.8 的上电流程）：
        // 它是 CH1116 时序——电荷泵用 0xAD 0x8A（不是 SH1106 的 0x8D），
        // 还要 0x33 设 VPP。esp_lcd 的 SH1106 驱动发的 0x8D 对它无效，
        // 所以驱动 init 之后按规格书整段再走一遍。
        struct PanelCmd {
            uint8_t cmd;
            uint8_t argc;
            uint8_t arg;
        };
        static const PanelCmd kPanelInit[] = {
            {0xAE, 0, 0x00},  // display off
            {0xD3, 1, 0x00},  // display offset 0
            {0x40, 0, 0x00},  // start line 0
            {0xAD, 1, 0x8A},  // charge pump on (CH1116)
            {0xA1, 0, 0x00},  // segment remap
            {0xC8, 0, 0x00},  // COM scan direction
            {0xDA, 1, 0x12},  // COM pins hardware config
            {0xA6, 0, 0x00},  // normal display
            {0x33, 0, 0x00},  // set VPP
            {0xA8, 1, 0x3F},  // multiplex ratio 1/64
            {0xD5, 1, 0x80},  // clock divide / osc
            {0x81, 1, 0xFF},  // contrast
            {0xD9, 1, 0x1F},  // pre-charge period
            {0xDB, 1, 0x40},  // VCOMH deselect
            {0xAF, 0, 0x00},  // display on
        };
        for (size_t i = 0; i < sizeof(kPanelInit) / sizeof(kPanelInit[0]); ++i) {
            uint8_t arg = kPanelInit[i].arg;
            esp_lcd_panel_io_tx_param(panel_io_, kPanelInit[i].cmd,
                                      kPanelInit[i].argc ? &arg : nullptr,
                                      kPanelInit[i].argc);
        }
        // 规格书建议 0xAF 之后延时 100 ms 再做显示数据写入
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_lcd_panel_invert_color(real_panel_, false);
        esp_lcd_panel_disp_on_off(real_panel_, true);
        ESP_LOGW(TAG, "timing: disp_on done at %lld ms", (long long)(esp_timer_get_time() / 1000));

        static uint8_t frame[DISPLAY_WIDTH * DISPLAY_HEIGHT / 8];
        memset(frame, 0, sizeof(frame));
        if (draw_boot_face) {
            DrawBootFace(frame);
        }
        for (int page = 0; page < DISPLAY_HEIGHT / 8; ++page) {
            esp_lcd_panel_io_tx_param(panel_io_, 0xB0 | page, nullptr, 0);
            esp_lcd_panel_io_tx_param(panel_io_, 0x02, nullptr, 0);
            esp_lcd_panel_io_tx_param(panel_io_, 0x10, nullptr, 0);
            int64_t t_page = esp_timer_get_time();
            esp_lcd_panel_io_tx_color(panel_io_, -1, frame + page * DISPLAY_WIDTH, DISPLAY_WIDTH);
            if (page < 2) {
                ESP_LOGW(TAG, "timing: page %d at %lld ms (took %lld ms)", page,
                         (long long)(esp_timer_get_time() / 1000),
                         (long long)((esp_timer_get_time() - t_page) / 1000));
            }
        }
        ESP_LOGW(TAG, "timing: frame flushed at %lld ms (bring-up took %lld ms)",
                 (long long)(esp_timer_get_time() / 1000),
                 (long long)((esp_timer_get_time() - t_begin) / 1000));
        g_diff_panel.real = real_panel_;
        g_diff_panel.valid = false;  // 面板 RAM 已被重写，下一帧必须全量画
        g_panel_ready = true;
    }

    // 只做“标记脏区”，真正的绘制交给 LVGL 自己的任务：
    // 在别的小栈任务里跑 lv_refr_now 会把绘制栈打穿（曾导致 2 s 后必崩）。
    void ForceRedraw() {
        if (lv_display_get_default() == nullptr) {
            return;
        }
        if (lvgl_port_lock(200)) {
            lv_obj_invalidate(lv_screen_active());
            lvgl_port_unlock();
        }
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
        LogBootHistory(TAG);
        PrintLastTrace(TAG);
        TraceStage(TAG, 1);
        InitializeDisplayI2c();
        TraceStage(TAG, 4);
        InitializeSh1106Display();
        TraceStage(TAG, 8);
        InitializeButtons();
        InitializeAsrWake();
        CompanionMotion::GetInstance().Init(GPIO_NUM_10, GPIO_NUM_11);
        TraceStage(TAG, 9);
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
