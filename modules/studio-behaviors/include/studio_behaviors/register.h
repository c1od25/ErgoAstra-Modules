/* SPDX-License-Identifier: MIT */
#pragma once
#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>

#define ZSB_VALUE(id, text) {.value = (id), .display_name = (text), \
                             .type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE}
#define ZSB_COMMANDS(array) {.param1_values = (array), .param1_values_len = ARRAY_SIZE(array)}

/* One adapter per translation unit. Name its DT_DRV_COMPAT and supply an
 * array of metadata sets, including any parameter ranges for that command. */
#define ZSB_REGISTER(sets_array, on_press, on_release, where)                                  \
    static const struct behavior_parameter_metadata zsb_metadata = {                          \
        .sets = (sets_array), .sets_len = ARRAY_SIZE(sets_array)};                             \
    static const struct behavior_driver_api zsb_driver = {                                    \
        .binding_pressed = (on_press), .binding_released = (on_release),                       \
        .locality = (where), .parameter_metadata = &zsb_metadata};                             \
    BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL,                            \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &zsb_driver)

static inline int zsb_noop(struct zmk_behavior_binding *binding,
                           struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}
