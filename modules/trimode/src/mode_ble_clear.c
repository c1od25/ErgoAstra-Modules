/*
 * Copyright (c) 2026 Lab RF24 demo
 * SPDX-License-Identifier: MIT
 *
 * Clear-BLE-bonds helper for the DUAL24 tri-mode left half (W+S combo):
 * clears the current profile's bonds so the next BLE mode entry advertises
 * openly for re-pairing. EVENT_SOURCE locality like &modelocal; compiled on
 * every variant (shared keymap must resolve it for the no-BLE receiver too)
 * and a no-op wherever host BLE profiles are not compiled.
 */
#define DT_DRV_COMPAT zmk_behavior_ble_clear

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>

#if IS_ENABLED(CONFIG_ZMK_BLE)
#include <zmk/ble.h>
#endif

static int on_ble_clear_binding_pressed(struct zmk_behavior_binding *binding,
                                        struct zmk_behavior_binding_event event)
{
    ARG_UNUSED(binding);
    ARG_UNUSED(event);
#if IS_ENABLED(CONFIG_ZMK_BLE) && \
    (!IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL) || \
     IS_ENABLED(CONFIG_ZMK_SPLIT_DUAL_ROLE))
    zmk_ble_clear_bonds();
#endif
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_ble_clear_binding_released(struct zmk_behavior_binding *binding,
                                         struct zmk_behavior_binding_event event)
{
    ARG_UNUSED(binding);
    ARG_UNUSED(event);
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_ble_clear_driver_api = {
    .binding_pressed = on_ble_clear_binding_pressed,
    .binding_released = on_ble_clear_binding_released,
    .locality = BEHAVIOR_LOCALITY_EVENT_SOURCE,
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,
                        &behavior_ble_clear_driver_api);
