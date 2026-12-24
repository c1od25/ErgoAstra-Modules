/* SPDX-License-Identifier: MIT */
/* A synchronized binding must validate and persist on all three devices.
 * Keep the native behavior on its owner, and a metadata-only peer elsewhere. */
#define DT_DRV_COMPAT zmk_behavior_studio_unlock
#include <zephyr/device.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>

static int inactive(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api api = {
    .binding_pressed = inactive,
    .binding_released = inactive,
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,
                        &api);
