#ifndef _COMPANION_MOTION_H_
#define _COMPANION_MOTION_H_

#include <driver/gpio.h>

// Two SG90 servos driven by LEDC (50 Hz, 14 bit).
//
// xiaozhi only exposes "device state changed" plus display/LED hooks, so the
// motion lives here: a 40 Hz task turns the current device state into a pan/nod
// target and slews towards it at <=3 degrees per tick (no jerking).
class CompanionMotion {
public:
    static CompanionMotion& GetInstance();

    void Init(gpio_num_t pan_gpio, gpio_num_t nod_gpio);
    void OnStateChanged(int device_state);

private:
    CompanionMotion() = default;
    ~CompanionMotion() = default;
    CompanionMotion(const CompanionMotion&) = delete;
    CompanionMotion& operator=(const CompanionMotion&) = delete;

    void set_target(float pan, float nod);
    static void task_entry(void* arg);
    void run();

    bool ready_ = false;
    float pan_deg_ = 90.0f;
    float nod_deg_ = 74.0f;
    float pan_target_ = 90.0f;
    float nod_target_ = 74.0f;
    int state_ = 0;
};

#endif  // _COMPANION_MOTION_H_
