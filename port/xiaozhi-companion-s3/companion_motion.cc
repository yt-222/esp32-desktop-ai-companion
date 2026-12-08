#include "companion_motion.h"

#include <application.h>
#include <driver/ledc.h>
#include <esp_log.h>
#include <esp_timer.h>

#include <cmath>

#define TAG "CompanionMotion"

namespace {
constexpr ledc_timer_t kTimer = LEDC_TIMER_1;
constexpr ledc_mode_t kMode = LEDC_LOW_SPEED_MODE;
constexpr ledc_channel_t kPanChannel = LEDC_CHANNEL_2;
constexpr ledc_channel_t kNodChannel = LEDC_CHANNEL_3;
constexpr int kTickMs = 25;          // 40 Hz
constexpr float kSlewDegPerTick = 3; // no jerking

// SG90 calibration: 0.5 ms .. 2.5 ms over 0..180 degrees, 14-bit at 50 Hz.
uint32_t angle_to_duty(float deg) {
    if (deg < 0) {
        deg = 0;
    }
    if (deg > 180) {
        deg = 180;
    }
    const uint32_t us = static_cast<uint32_t>(500 + deg * 2000.0f / 180.0f);
    return us * 16384u / 20000u;
}

float slew(float current, float target) {
    const float delta = target - current;
    if (delta > kSlewDegPerTick) {
        return current + kSlewDegPerTick;
    }
    if (delta < -kSlewDegPerTick) {
        return current - kSlewDegPerTick;
    }
    return target;
}
}  // namespace

CompanionMotion& CompanionMotion::GetInstance() {
    static CompanionMotion instance;
    return instance;
}

void CompanionMotion::Init(gpio_num_t pan_gpio, gpio_num_t nod_gpio) {
    ledc_timer_config_t timer = {};
    timer.speed_mode = kMode;
    timer.duty_resolution = LEDC_TIMER_14_BIT;
    timer.timer_num = kTimer;
    timer.freq_hz = 50;
    timer.clk_cfg = LEDC_AUTO_CLK;
    if (ledc_timer_config(&timer) != ESP_OK) {
        ESP_LOGE(TAG, "LEDC timer init failed");
        return;
    }

    ledc_channel_config_t pan = {};
    pan.gpio_num = pan_gpio;
    pan.speed_mode = kMode;
    pan.channel = kPanChannel;
    pan.intr_type = LEDC_INTR_DISABLE;
    pan.timer_sel = kTimer;
    pan.duty = angle_to_duty(90);
    pan.hpoint = 0;
    ledc_channel_config(&pan);

    ledc_channel_config_t nod = {};
    nod.gpio_num = nod_gpio;
    nod.speed_mode = kMode;
    nod.channel = kNodChannel;
    nod.intr_type = LEDC_INTR_DISABLE;
    nod.timer_sel = kTimer;
    nod.duty = angle_to_duty(74);
    nod.hpoint = 0;
    ledc_channel_config(&nod);

    pan_deg_ = 90;
    nod_deg_ = 74;
    pan_target_ = 90;
    nod_target_ = 74;
    ready_ = true;

    xTaskCreate(&CompanionMotion::task_entry, "companion_motion", 3072, this, 3, nullptr);
    ESP_LOGI(TAG, "servos ready: pan=GPIO%d nod=GPIO%d (50 Hz, 14 bit)", static_cast<int>(pan_gpio),
             static_cast<int>(nod_gpio));
}

void CompanionMotion::task_entry(void* arg) {
    static_cast<CompanionMotion*>(arg)->run();
}

void CompanionMotion::set_target(float pan, float nod) {
    pan_target_ = pan;
    nod_target_ = nod;
}

void CompanionMotion::OnStateChanged(int device_state) {
    state_ = device_state;
}

void CompanionMotion::run() {
    int64_t tick = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(kTickMs));
        tick++;
        const float t = static_cast<float>(esp_timer_get_time()) / 1000.0f;

        switch (state_) {
            case kDeviceStateIdle:
                set_target(90.0f + 8.0f * sinf(t / 2600.0f), 74.0f + 3.0f * sinf(t / 3900.0f));
                break;
            case kDeviceStateConnecting:
                set_target(90.0f, 70.0f);
                break;
            case kDeviceStateListening:
            case kDeviceStateAudioTesting:
                set_target(90.0f + 5.0f * sinf(t / 3000.0f), 66.0f);
                break;
            case kDeviceStateSpeaking:
            case kDeviceStateNotifying:
                set_target(90.0f + 5.0f * sinf(t / 2400.0f), 74.0f + 7.0f * sinf(t / 380.0f));
                break;
            case kDeviceStateActivating:
            case kDeviceStateStarting:
                set_target(90.0f + 12.0f * sinf(t / 1200.0f), 78.0f);
                break;
            case kDeviceStateWifiConfiguring:
                set_target(80.0f, 82.0f);
                break;
            case kDeviceStateUpgrading:
                set_target(90.0f, 62.0f);
                break;
            default:
                set_target(90.0f, 74.0f);
                break;
        }

        pan_deg_ = slew(pan_deg_, pan_target_);
        nod_deg_ = slew(nod_deg_, nod_target_);
        ledc_set_duty(kMode, kPanChannel, angle_to_duty(pan_deg_));
        ledc_update_duty(kMode, kPanChannel);
        ledc_set_duty(kMode, kNodChannel, angle_to_duty(nod_deg_));
        ledc_update_duty(kMode, kNodChannel);

        if ((tick % 400) == 0) {
            ESP_LOGD(TAG, "pan=%.1f nod=%.1f state=%d", pan_deg_, nod_deg_, state_);
        }
    }
}
