#include "led.h"

#include "hardware/gpio.h"
#include "hardware/pwm.h"

#define LED_PIN PICO_DEFAULT_LED_PIN
static uint slice, chan;

void led_init(void) {
    gpio_set_function(LED_PIN, GPIO_FUNC_PWM);
    slice = pwm_gpio_to_slice_num(LED_PIN);
    chan = pwm_gpio_to_channel(LED_PIN);
    pwm_config c = pwm_get_default_config();
    pwm_config_set_wrap(&c, 4095);                    // 12-bit brightness, about 49 kHz at 200 MHz
    pwm_config_set_output_polarity(&c, chan == PWM_CHAN_A, chan == PWM_CHAN_B);   // active low
    pwm_init(slice, &c, true);
    pwm_set_chan_level(slice, chan, 0);
}

// A triangle 0..1..0 over the period, squared and squared again: a soft, eye-friendly breath.
static uint32_t breath(uint32_t now_ms, uint32_t period_ms) {
    uint32_t p = now_ms % period_ms, half = period_ms / 2;
    uint32_t x = p < half ? p * 4095 / half : (period_ms - p) * 4095 / half;   // 0..4095..0
    uint32_t x2 = x * x / 4095;
    return x2 * x2 / 4095;
}

void led_update(led_mode_t mode, uint32_t now_ms) {
    uint32_t level;
    switch (mode) {
    case LED_SERVING: level = 40 + breath(now_ms, 4000) * 3 / 4; break;   // never fully off: "alive"
    case LED_BANNER: level = breath(now_ms, 600); break;
    default: {   // two short blinks a second
        uint32_t p = now_ms % 1000;
        level = (p < 80 || (p >= 200 && p < 280)) ? 4095 : 0;
    }
    }
    pwm_set_chan_level(slice, chan, (uint16_t)level);
}
