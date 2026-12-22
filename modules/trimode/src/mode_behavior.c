/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 *
 * GLOBAL-locality behavior: executes on the active central and is relayed by
 * the core INVOKE_BEHAVIOR path to every connected peripheral, so all boards
 * converge on the same mode. binding param1: 0 = cycle, else target mode + 1
 * (1 = dongle, 2 = ble, 3 = wired).
 */
#define DT_DRV_COMPAT zmk_behavior_mode

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include <zmk_feature_trimode/mode.h>

static int on_mode_binding_pressed(struct zmk_behavior_binding *binding,
                                   struct zmk_behavior_binding_event event)
{
    if (binding->param1 > 0 && binding->param1 <= LAB_MODE_WIRED + 1) {
        lab_mode_set(binding->param1 - 1);
    } else {
        lab_mode_cycle();
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_mode_binding_released(struct zmk_behavior_binding *binding,
                                    struct zmk_behavior_binding_event event)
{
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_mode_driver_api = {
    .binding_pressed = on_mode_binding_pressed,
    .binding_released = on_mode_binding_released,
    .locality = BEHAVIOR_LOCALITY_GLOBAL,
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL,
                        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_mode_driver_api);
