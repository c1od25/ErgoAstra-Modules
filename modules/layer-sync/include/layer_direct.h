/* SPDX-License-Identifier: MIT */
#pragma once

#include <esb.h>
#include "layer_session.h"

struct ls_radio_owner {
    /* Only grant when USB HID is ready and the normal radio path is stopped. */
    int (*claim)(void);
    void (*release)(void);
    esb_event_handler notify;
};

struct ls_direct {
    struct ls_channel channel;
    const struct ls_radio_owner *owner;
    bool listening;
};

/* Serialize from the mode/radio worker. notify may wake it, never run it in ISR. */
int ls_direct_start(struct ls_direct *d, const struct ls_radio_owner *owner,
                    enum ls_product product, enum ls_node self, const uint8_t key[16],
                    uint8_t rf_channel, uint32_t now, uint32_t timeout);
int ls_direct_step(struct ls_direct *d, uint32_t now, bool poll_due);
void ls_direct_stop(struct ls_direct *d);
