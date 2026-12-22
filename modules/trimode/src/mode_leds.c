/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 *
 * DUAL24 half mode LEDs (CONFIG_ZMK_TRIMODE_STANDALONE_HALF only).
 * Driven straight from apply_mode(), so the LEDs are always the ground truth
 * of the effective mode — including settings-load at boot. The whole file
 * compiles out on every other variant, so the DT node labels below only need
 * to exist in the rf_left / rf_right overlays.
 */
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(lab_mode_leds, CONFIG_LOG_DEFAULT_LEVEL);

#if CONFIG_ZMK_TRIMODE_STANDALONE_HALF

#include <zmk_feature_trimode/mode.h>

static const struct gpio_dt_spec led_wired = GPIO_DT_SPEC_GET(DT_NODELABEL(mode_led_wired), gpios);
static const struct gpio_dt_spec led_rf = GPIO_DT_SPEC_GET(DT_NODELABEL(mode_led_rf), gpios);
#if (CONFIG_ZMK_TRIMODE_HOST_HALF || CONFIG_ZMK_SPLIT_BLE) && DT_NODE_EXISTS(DT_NODELABEL(mode_led_ble))
static const struct gpio_dt_spec led_ble = GPIO_DT_SPEC_GET(DT_NODELABEL(mode_led_ble), gpios);
#endif

void lab_mode_leds_set(uint8_t mode) {
    /* gpio_pin_set_dt() applies the polarity declared by each board. */
    if (gpio_is_ready_dt(&led_wired)) {
        gpio_pin_set_dt(&led_wired, mode == LAB_MODE_WIRED ? 1 : 0);
    }
    if (gpio_is_ready_dt(&led_rf)) {
        gpio_pin_set_dt(&led_rf, mode == LAB_MODE_DONGLE ? 1 : 0);
    }
#if (CONFIG_ZMK_TRIMODE_HOST_HALF || CONFIG_ZMK_SPLIT_BLE) && DT_NODE_EXISTS(DT_NODELABEL(mode_led_ble))
    if (gpio_is_ready_dt(&led_ble)) {
        gpio_pin_set_dt(&led_ble, mode == LAB_MODE_BLE ? 1 : 0);
    }
#endif
}

void lab_mode_leds_off(void) {
    /* ZMK idle: blank every LED. The mode is restored by lab_mode_leds_set()
     * on the next activity, using lab_mode_current(). */
    if (gpio_is_ready_dt(&led_wired)) {
        gpio_pin_set_dt(&led_wired, 0);
    }
    if (gpio_is_ready_dt(&led_rf)) {
        gpio_pin_set_dt(&led_rf, 0);
    }
#if (CONFIG_ZMK_TRIMODE_HOST_HALF || CONFIG_ZMK_SPLIT_BLE) && DT_NODE_EXISTS(DT_NODELABEL(mode_led_ble))
    if (gpio_is_ready_dt(&led_ble)) {
        gpio_pin_set_dt(&led_ble, 0);
    }
#endif
}

static int lab_mode_leds_init(void) {
    if (gpio_is_ready_dt(&led_wired)) {
        gpio_pin_configure_dt(&led_wired, GPIO_OUTPUT_INACTIVE);
    }
    if (gpio_is_ready_dt(&led_rf)) {
        gpio_pin_configure_dt(&led_rf, GPIO_OUTPUT_INACTIVE);
    }
#if (CONFIG_ZMK_TRIMODE_HOST_HALF || CONFIG_ZMK_SPLIT_BLE) && DT_NODE_EXISTS(DT_NODELABEL(mode_led_ble))
    if (gpio_is_ready_dt(&led_ble)) {
        gpio_pin_configure_dt(&led_ble, GPIO_OUTPUT_INACTIVE);
    }
#endif
    /* Show the effective mode even if apply_mode ran before this init. */
    lab_mode_leds_set(lab_mode_current());
    return 0;
}

SYS_INIT(lab_mode_leds_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

#endif /* CONFIG_ZMK_TRIMODE_STANDALONE_HALF */
