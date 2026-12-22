/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/drivers/entropy.h>
#include "layer_session.h"

int ls_random(uint8_t challenge[16]) {
    const struct device *rng = DEVICE_DT_GET(DT_CHOSEN(zephyr_entropy));
    return device_is_ready(rng) ? entropy_get_entropy(rng, challenge, 16) : -ENODEV;
}
