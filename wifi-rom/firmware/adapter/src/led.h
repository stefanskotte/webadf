#pragma once
#include <stdint.h>

// The adapter's LED (GP45, active low), dimmed by hardware PWM so it can breathe instead of blink.
typedef enum {
    LED_SERVING,    // slow breath (4 s): serving an image
    LED_BANNER,     // quick pulse (0.6 s): the switch banner is up
    LED_NO_IMAGE,   // double blink: no valid image, not driving the bus
} led_mode_t;

void led_init(void);
// Call every few ms with the time; sets the brightness for that moment of the pattern.
void led_update(led_mode_t mode, uint32_t now_ms);
