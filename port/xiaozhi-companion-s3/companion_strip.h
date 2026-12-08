#ifndef _COMPANION_STRIP_H_
#define _COMPANION_STRIP_H_

#include "led.h"

#include <driver/gpio.h>
#include <esp_timer.h>
#include <led_strip.h>

// WS2812B strip driven by the RMT backend from espressif/led_strip.
//
// xiaozhi only tells the Led object "the device state changed", so this class
// owns the animation: a 40 ms timer advances a triangle wave (breathing) or a
// toggle (blinking) and rewrites all pixels. It deliberately keeps the palette
// of the self-developed firmware so both builds look like the same robot.
class CompanionStrip : public Led {
public:
    CompanionStrip(gpio_num_t gpio, uint16_t led_count);
    ~CompanionStrip() override;

    void OnStateChanged() override;

private:
    enum class Mode { kOff, kBreath, kBlink };

    void flush(int r, int g, int b);
    void start_breath(int r, int g, int b, int low, int high, int period_ms);
    void start_blink(int r, int g, int b, int period_ms);
    void stop();

    static void on_tick(void* arg);
    void tick();

    led_strip_handle_t strip_ = nullptr;
    esp_timer_handle_t timer_ = nullptr;
    uint16_t count_ = 0;

    Mode mode_ = Mode::kOff;
    int r_ = 0;
    int g_ = 0;
    int b_ = 0;
    int low_ = 0;
    int high_ = 0;
    int period_ms_ = 6000;
    uint32_t phase_ = 0;
    bool blink_on_ = false;
};

#endif  // _COMPANION_STRIP_H_
