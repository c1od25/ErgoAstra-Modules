#pragma once

#include <dt-bindings/zmk/studio-behaviors.h>

#ifndef __DTS__
#include <stdint.h>
#include <string.h>
struct zmk_behavior_binding;
struct zmk_behavior_binding_event;
int zsb_output_press(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event);
uint8_t zsb_output_query(uint32_t position);
void zsb_apply_output(uint8_t selection);

/* A nonzero query requests a decision from the receiver. The local choice
 * is retained for disconnected operation, never trusted by the receiver. */
#define ZSB_QUERY_ONLY 0xff
#define ZSB_SYNC_OUTPUT 12
#define ZSB_GLOBAL OUT_BOTH_FLAG

/* Owned solely by the receiver sync worker. Do not switch a peer that
 * comes back online later. Each command is offered on one ping only. */
struct zsb_pending {
    int64_t until;
    uint8_t selection;
};
static inline uint8_t zsb_route(struct zsb_pending pending[2], uint8_t src, uint8_t value,
                                int64_t now) {
    if (value == ZSB_QUERY_ONLY) {
        return 0;
    }
    if (value & ZSB_GLOBAL) {
        value &= ~ZSB_GLOBAL;
        pending[src ^ 1] = (struct zsb_pending){now + 2500, value};
    }
    return value;
}
static inline uint8_t zsb_take(struct zsb_pending *slot, int64_t now) {
    uint8_t value = now < slot->until ? slot->selection : 0;
    slot->selection = 0;
    return value;
}

/* Input must already have passed CCM authentication in the downlink domain. */
static inline uint8_t zsb_reply_selection(const uint8_t reply[12], const uint8_t nonce[8],
                                            uint8_t source) {
    return reply[0] == source && reply[2] == 0xfb && reply[3] == ZSB_SYNC_OUTPUT &&
           !memcmp(reply + 4, nonce, 8) ? reply[1] : 0;
}
#endif
