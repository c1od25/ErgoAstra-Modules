/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 *
 * EVENT_SOURCE-locality twin of the tri-mode &mode behavior: executes on the
 * board where the key was physically pressed, in both split roles. Used by
 * the DUAL24 left half's dedicated toggle key (keymap pos 4, the "A" key):
 *   wireless (peripheral) -> runs on the left, flips to WIRED;
 *   wired (central)       -> runs on the left, flips to DONGLE.
 * Binding param1: 0 = cycle (DUALROLE toggle), else target mode + 1.
 * The shared GLOBAL &mode behavior is untouched (tri-mode still needs the
 * central-execute + relay fan-out).
 */
#define DT_DRV_COMPAT zmk_behavior_mode_local

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include <zmk_feature_trimode/mode.h>

static int on_mode_local_binding_pressed(struct zmk_behavior_binding *binding,
                                         struct zmk_behavior_binding_event event) {
    if (binding->param1 > 0 && binding->param1 <= LAB_MODE_WIRED + 1) {
        lab_mode_set(binding->param1 - 1);
    } else {
        lab_mode_cycle();
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_mode_local_binding_released(struct zmk_behavior_binding *binding,
                                          struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_mode_local_driver_api = {
    .binding_pressed = on_mode_local_binding_pressed,
    .binding_released = on_mode_local_binding_released,
    .locality = BEHAVIOR_LOCALITY_EVENT_SOURCE,
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,
                        &behavior_mode_local_driver_api);
