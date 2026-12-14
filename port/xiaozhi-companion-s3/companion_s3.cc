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
// 上一次真正送到面板的整屏内容（页格式），用来跳过没变化的页
static uint8_t s_sent[DISPLAY_WIDTH * DISPLAY_HEIGHT / 8];
static bool s_sent_valid = false;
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
        self->valid = false;
        NotifyFlushDone();
        return ESP_OK;
    }

    // 限帧：UI 动画 25 fps 时每帧要占 22 ms I2C，会抢 UDP 音频的接收时间片。
    // 12 fps 够看；丢掉的帧下一次会重画成当前状态。
    static int64_t s_last_flush_us = 0;
    const int64_t now_us_pacing = esp_timer_get_time();
    if (s_last_flush_us != 0 && now_us_pacing - s_last_flush_us < 80000) {
        NotifyFlushDone();
        return ESP_OK;
    }
    s_last_flush_us = now_us_pacing;

    // esp_lvgl_port 的 oled_buffer 已经是「页格式、纵向位、1=亮」：
    //   byte = hor_res*(y>>3) + x, bit = 1<<(y%8)
    // 与面板 0xA6 正常显示的口径一致，所以直接透传，既不转置也不取反。
    const auto *src = static_cast<const uint8_t *>(color_data);
    const int kPages = DISPLAY_HEIGHT / 8;
    int sent_pages = 0;

    for (int page = 0; page < kPages; ++page) {
        const uint8_t *row = src + page * DISPLAY_WIDTH;
        uint8_t *shadow_row = self->shadow + page * DISPLAY_WIDTH;
        uint8_t *sent_row = s_sent + page * DISPLAY_WIDTH;
        bool changed = false;
        for (int x = 0; x < DISPLAY_WIDTH; ++x) {
            const uint8_t v = row[x];   // oled_buffer 的数据本身就是 1=亮，直接透传
            if (shadow_row[x] != v) {
                shadow_row[x] = v;
                changed = true;
            }
        }
        if (!changed && s_sent_valid) {
            continue;
        }
        esp_lcd_panel_io_tx_param(self->io, 0xB0 | page, nullptr, 0);
        esp_lcd_panel_io_tx_param(self->io, 0x02, nullptr, 0);
        esp_lcd_panel_io_tx_param(self->io, 0x10, nullptr, 0);
        esp_err_t err = esp_lcd_panel_io_tx_color(self->io, -1, shadow_row, DISPLAY_WIDTH);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "page %d write failed: %s", page, esp_err_to_name(err));
            s_sent_valid = false;
            NotifyFlushDone();
            return err;
        }
        memcpy(sent_row, shadow_row, DISPLAY_WIDTH);
        ++sent_pages;
    }
    s_sent_valid = true;

    static uint32_t stat_frames = 0;
    static uint32_t stat_pages = 0;
    static int64_t stat_since = 0;
    ++stat_frames;
    stat_pages += sent_pages;
    const int64_t now_us = esp_timer_get_time();
    if (stat_since == 0) {
        stat_since = now_us;
    } else if (now_us - stat_since > 5000000) {
        const float secs = (now_us - stat_since) / 1000000.0f;
        ESP_LOGI(TAG, "display load: %.1f flush/s, %.1f pages/s", stat_frames / secs, stat_pages / secs);
        stat_frames = 0;
        stat_pages = 0;
        stat_since = now_us;
    }
    if (sent_pages == 0) {
        NotifyFlushDone();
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
    // 几何标定图：外框 / 中线 / 四角方块 / 左上角 16x8 实心块，
    // 用来从照片上反推列偏移、镜像、页映射是否正常。
    for (int x = 0; x < DISPLAY_WIDTH; ++x) {
        fb_px(fb, x, 0, true);
        fb_px(fb, x, DISPLAY_HEIGHT - 1, true);
    }
    for (int y = 0; y < DISPLAY_HEIGHT; ++y) {
        fb_px(fb, 0, y, true);
        fb_px(fb, DISPLAY_WIDTH - 1, y, true);
    }
    for (int x = 0; x < DISPLAY_WIDTH; ++x) {
        fb_px(fb, x, DISPLAY_HEIGHT / 2, true);
    }
    for (int y = 0; y < DISPLAY_HEIGHT; ++y) {
        fb_px(fb, DISPLAY_WIDTH / 2, y, true);
    }
    for (int y = 8; y < 16; ++y) {
        for (int x = 8; x < 24; ++x) {
            fb_px(fb, x, y, true);
        }
    }
    for (int y = 48; y < 56; ++y) {
        for (int x = 104; x < 120; ++x) {
            fb_px(fb, x, y, true);
        }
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
            .scl_speed_hz = 400 * 1000,   // 8 页/帧从 ~88 ms 降到 ~22 ms，给音频让路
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
        }
        return err == ESP_OK;
    }

    // 完全照抄这批屏自带的 51 例程 Initial_LY096BG30()（1.3寸OLED 1106 I2C 例程），
    // 不再用驱动默认表，避免"少发/多发寄存器"。
    void PanelVendorInit() {
        auto cmd = [this](uint8_t c) { esp_lcd_panel_io_tx_param(panel_io_, c, nullptr, 0); };
        auto cmd1 = [this](uint8_t c, uint8_t v) {
            uint8_t param = v;
            esp_lcd_panel_io_tx_param(panel_io_, c, &param, 1);
        };
        cmd(0xAE);            // display off
        cmd1(0x20, 0x10);     // page addressing mode
        cmd(0xB0);            // page start
        cmd(0xC8);            // COM scan direction reversed
        cmd(0x02);            // low column = 2 (SH1106 的 132 列 RAM)
        cmd(0x10);            // high column
        cmd(0x40);            // start line 0
        cmd1(0x81, 0x7F);     // contrast
        cmd(0xA1);            // segment remap
        cmd(0xA6);            // normal display
        cmd1(0xA8, 0x3F);     // multiplex 1/64
        cmd(0xA4);            // output follows RAM
        cmd1(0xD3, 0x00);     // display offset 0
        cmd1(0xD5, 0xF0);     // clock divide
        cmd1(0xD9, 0x22);     // pre-charge
        cmd1(0xDA, 0x12);     // COM pins
        cmd1(0xDB, 0x20);     // VCOMH
        cmd1(0x8D, 0x14);     // charge pump on
        vTaskDelay(pdMS_TO_TICKS(100));
        cmd(0xAF);            // display on
        vTaskDelay(pdMS_TO_TICKS(50));
        ESP_LOGW(TAG, "vendor init sequence sent");
    }

    void BringUpPanel(bool draw_boot_face) {
        int64_t t_begin = esp_timer_get_time();
        if (!PanelReady()) {
            ESP_LOGW(TAG, "panel not responding yet at %lld ms; defer bring-up",
                     (long long)(esp_timer_get_time() / 1000));
            return;
        }
        esp_lcd_panel_reset(real_panel_);
        PanelVendorInit();
        ESP_LOGW(TAG, "timing: panel_init done at %lld ms (took %lld ms)",
                 (long long)(esp_timer_get_time() / 1000),
                 (long long)((esp_timer_get_time() - t_begin) / 1000));
        // 新模块按驱动默认的 SH1106 初始化，不再补上家的寄存器值。
        esp_lcd_panel_invert_color(real_panel_, false);
        esp_lcd_panel_disp_on_off(real_panel_, true);
        ESP_LOGW(TAG, "timing: disp_on done at %lld ms", (long long)(esp_timer_get_time() / 1000));

        static uint8_t frame[DISPLAY_WIDTH * DISPLAY_HEIGHT / 8];
        memset(frame, 0, sizeof(frame));
        (void)draw_boot_face;   // 不再画开机图，屏幕保持黑，等 LVGL 首帧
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
        memcpy(g_diff_panel.shadow, frame, sizeof(frame));
        s_sent_valid = false;
        g_diff_panel.real = real_panel_;
        g_diff_panel.valid = false;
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
