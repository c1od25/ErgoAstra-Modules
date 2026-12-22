/* SPDX-License-Identifier: MIT */
#pragma once
#if CONFIG_LAB_RF24_NATIVE_ESB
#include "radio_positions.h"
#else
#include <zmk/matrix.h>

/* EA3 uses a contiguous 36 + 35 layout. EAair interleaves its rows. */
static inline int air_position(uint8_t side, uint8_t pos, bool decode) {
#if CONFIG_ZMK_SPLIT_ROLE_CENTRAL
    const int split = CONFIG_LAB_RF24_SOURCE1_POSITION_OFFSET;
    int global = pos + (side ? split : 0);
    return decode && side <= 1 && global < (side ? ZMK_KEYMAP_LEN : split) ? global : -EINVAL;
#else
    int local = pos - CONFIG_LAB_RF24_POSITION_OFFSET;
    return !decode && side == CONFIG_LAB_RF24_PERIPHERAL_ID && pos < ZMK_KEYMAP_LEN &&
           local >= 0 && local < (side ? 35 : 36) ? local : -EINVAL;
#endif
}
#endif
