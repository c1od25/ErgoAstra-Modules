/* SPDX-License-Identifier: MIT */
#pragma once
#include "eap4_session.h"

/* Zero-initialize one per half, serialize with the radio owner. Time is ms.
 * The receiver keeps two independent instances indexed by the physical pipe. */
struct eap4_keyboard {
    struct eap4_session session;
    struct eap4_input keys;
    uint32_t last_rx, timeout;
    bool receiver, idle, request_feedback;
    struct {
        uint32_t sent_at[8], samples;
        int32_t offset_ms;
        uint16_t peer_sequence;
        /* EA3 TIME: 2 us phase + 1, high bit signals recent peer traffic. */
        uint16_t slot;
        uint32_t slot_echo;
    } stats;
};

int eap4_keyboard_start(struct eap4_keyboard *k, enum eap4_product product,
                        enum eap4_node half, bool receiver, const uint8_t root[16],
                        int (*entropy)(uint8_t out[16]), uint32_t now, uint32_t timeout);
/* Return receiver positions to release. Sender retains held state across epochs. */
uint64_t eap4_keyboard_stop(struct eap4_keyboard *k);
bool eap4_keyboard_due(const struct eap4_keyboard *k, uint32_t now);
/* Call only with the dequeued stream bitmap, never a future scan. */
int eap4_keyboard_bitmap(struct eap4_keyboard *k, uint64_t held, uint32_t now);
/* On the sender call eap4_edge(&k->keys, ...) in scan order, including during
 * discovery. Send periodically even without events. On PRX preload for next ACK. */
int eap4_keyboard_tx(struct eap4_keyboard *k, uint32_t now, uint8_t out[EAP4_MAX]);
/* Success: consume plan once, then preload the next response. Negative returns
 * leave plan untouched. On timeout stop/release before opening a fresh epoch. */
int eap4_keyboard_rx(struct eap4_keyboard *k, uint32_t now, const uint8_t *frame,
                     size_t len, struct eap4_recovery *plan);
