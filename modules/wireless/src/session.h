/* SPDX-License-Identifier: MIT */
#pragma once
#include "eap4_keyboard.h"
#include "rf24_radio.h"

/* Allow a missed idle heartbeat plus scheduling jitter, without extending
 * the release deadline for a key held on a disconnected half. */
#define WIRELESS_IDLE_WINDOW_MS MAX(CONFIG_LAB_RF24_SEEN_WINDOW_MS, \
                                  2U * CONFIG_LAB_RF24_IDLE_KEEPALIVE_MS + 500U)

struct wireless_update {
    uint64_t before, held;
    struct eap4_recovery plan;
    uint8_t side;
    bool idle;
};
int wireless_receive_keys(const struct wireless_frame *frame, struct wireless_update *update);
void wireless_restore_feedback(void);
int wireless_send_keys(uint64_t held, bool idle);
bool wireless_connecting(void);
bool wireless_feedback_due(uint32_t now);
void wireless_disconnect(void);
