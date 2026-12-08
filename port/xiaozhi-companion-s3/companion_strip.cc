#include "companion_strip.h"

#include <application.h>
#include <esp_log.h>

#include "motion/companion_motion.h"

#define TAG "CompanionStrip"

namespace {
constexpr int kTickMs = 40;

constexpr int kWarmR = 255, kWarmG = 96, kWarmB = 0;      // idle: warm orange
constexpr int kGreenR = 0, kGreenG = 180, kGreenB = 40;   // listening
constexpr int kWhiteR = 255, kWhiteG = 170, kWhiteB = 90; // speaking
constexpr int kCyanR = 0, kCyanG = 140, kCyanB = 180;     // activating
constexpr int kBlueR = 0, kBlueG = 60, kBlueB = 200;      // wifi / connecting
}  // namespace

CompanionStrip::CompanionStrip(gpio_num_t gpio, uint16_t led_count) : count_(led_count) {
    led_strip_config_t strip_config = {};
    strip_config.strip_gpio_num = gpio;
    strip_config.max_leds = led_count;
    strip_config.color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB;
    strip_config.led_model = LED_MODEL_WS2812;

    led_strip_rmt_config_t rmt_config = {};
    rmt_config.resolution_hz = 10 * 1000 * 1000;

    esp_err_t err = led_strip_new_rmt_device(&strip_config, &rmt_config, &strip_);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "WS2812B init failed: %s", esp_err_to_name(err));
        strip_ = nullptr;
        return;
    }
    led_strip_clear(strip_);

    esp_timer_create_args_t args = {};
    args.callback = &CompanionStrip::on_tick;
    args.arg = this;
    args.dispatch_method = ESP_TIMER_TASK;
    args.name = "companion_strip";
    ESP_ERROR_CHECK(esp_timer_create(&args, &timer_));

    ESP_LOGI(TAG, "WS2812B ready: %u LED(s) on GPIO%d", static_cast<unsigned>(led_count),
             static_cast<int>(gpio));
}

CompanionStrip::~CompanionStrip() {
    stop();
    if (timer_ != nullptr) {
        esp_timer_delete(timer_);
    }
    if (strip_ != nullptr) {
        led_strip_del(strip_);
    }
}

void CompanionStrip::flush(int r, int g, int b) {
    if (strip_ == nullptr) {
        return;
    }
    for (uint16_t i = 0; i < count_; i++) {
        led_strip_set_pixel(strip_, i, r, g, b);
    }
    led_strip_refresh(strip_);
}

void CompanionStrip::stop() {
    if (timer_ != nullptr) {
        esp_timer_stop(timer_);
    }
    mode_ = Mode::kOff;
    flush(0, 0, 0);
}

void CompanionStrip::start_breath(int r, int g, int b, int low, int high, int period_ms) {
    r_ = r;
    g_ = g;
    b_ = b;
    low_ = low;
    high_ = high;
    period_ms_ = period_ms;
    phase_ = 0;
    mode_ = Mode::kBreath;
    if (timer_ != nullptr) {
        esp_timer_stop(timer_);
        esp_timer_start_periodic(timer_, kTickMs * 1000);
    }
}

void CompanionStrip::start_blink(int r, int g, int b, int period_ms) {
    r_ = r;
    g_ = g;
    b_ = b;
    period_ms_ = period_ms;
    blink_on_ = true;
    phase_ = 0;
    mode_ = Mode::kBlink;
    if (timer_ != nullptr) {
        esp_timer_stop(timer_);
        esp_timer_start_periodic(timer_, kTickMs * 1000);
    }
    flush(r, g, b);
}

void CompanionStrip::on_tick(void* arg) {
    static_cast<CompanionStrip*>(arg)->tick();
}

void CompanionStrip::tick() {
    if (mode_ == Mode::kOff) {
        return;
    }
    phase_ += static_cast<uint32_t>(kTickMs) * 256u / static_cast<uint32_t>(period_ms_);
    uint32_t p = phase_ & 0xFFu;
    uint32_t triangle = (p < 128u) ? p * 2u : (255u - p) * 2u;

    if (mode_ == Mode::kBreath) {
        int level = low_ + static_cast<int>((high_ - low_) * static_cast<int>(triangle) / 255);
        flush(r_ * level / 255, g_ * level / 255, b_ * level / 255);
    } else if (mode_ == Mode::kBlink) {
        if (p >= 128u) {
            blink_on_ = !blink_on_;
            if (blink_on_) {
                flush(r_, g_, b_);
            } else {
                flush(0, 0, 0);
            }
        }
    }
}

void CompanionStrip::OnStateChanged() {
    auto& app = Application::GetInstance();
    const auto state = app.GetDeviceState();

    // 舵机与灯带共用同一个状态源，动作和灯效始终同步。
    CompanionMotion::GetInstance().OnStateChanged(state);

    switch (state) {
        case kDeviceStateIdle:
            start_breath(kWarmR, kWarmG, kWarmB, 2, 120, 6000);
            break;
        case kDeviceStateConnecting:
            start_blink(kBlueR, kBlueG, kBlueB, 400);
            break;
        case kDeviceStateListening:
        case kDeviceStateAudioTesting:
            start_breath(kGreenR, kGreenG, kGreenB, 40, 190, 3000);
            break;
        case kDeviceStateSpeaking:
        case kDeviceStateNotifying:
            start_breath(kWhiteR, kWhiteG, kWhiteB, 110, 210, 1500);
            break;
        case kDeviceStateActivating:
        case kDeviceStateStarting:
            start_breath(kCyanR, kCyanG, kCyanB, 20, 120, 2500);
            break;
        case kDeviceStateWifiConfiguring:
            start_blink(kBlueR, kBlueG, kBlueB, 500);
            break;
        case kDeviceStateUpgrading:
            start_blink(kGreenR, kGreenG, kGreenB, 120);
            break;
        default:
            stop();
            break;
    }
}
