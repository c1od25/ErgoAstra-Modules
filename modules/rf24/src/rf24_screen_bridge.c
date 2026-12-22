/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 *
 * Strong provider for the dongle-screen theme's weak hook
 * (theme_keyboard_idle in zmk-feature-dongle-screen/ui/src/theme.c). It makes the screen
 * accent follow whether BOTH RF24 halves are in shallow sleep, instead of the
 * screen's local key-activity timeout.
 *
 * The prototype is repeated here on purpose: this module must not take a
 * compile-time include path dependency on the dongle-screen shield's include
 * directory. The signature must stay identical to theme.h / theme.c.
 *
 * Built only for the screen dongle (central role + ZMK_DISPLAY); on halves and
 * the BLE/other builds the weak fallback in theme.c is used instead.
 */
#include <stdbool.h>

#include "rf24_central.h"

bool theme_keyboard_idle(bool *handled);

bool theme_keyboard_idle(bool *handled) {
    if (handled) {
        *handled = true;
    }
    return lab_rf24_central_all_idle();
}
