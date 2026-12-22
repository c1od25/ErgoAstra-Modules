/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include "eap4.h"

static unsigned position(uint8_t edge) { return (edge & 0x7fu) - 1u; }

int eap4_edge(struct eap4_input *tx, unsigned pos, bool pressed, uint16_t time_ms) {
    if (pos >= EAP4_POSITIONS) {
        return -EINVAL;
    }
    uint64_t bit = UINT64_C(1) << pos;
    if (!!(tx->held & bit) == pressed) {
        return -EALREADY;
    }
    unsigned n = 0;
    while (n < EAP4_HISTORY && tx->edges[n]) {
        n++;
    }
    if (n == EAP4_HISTORY) {
        n--;
        memmove(tx->edges, tx->edges + 1, n);
    }
    tx->edges[n] = (pos + 1) | (pressed ? 0x80u : 0);
    tx->held ^= bit;
    tx->seq++;
    tx->time_ms = time_ms;
    return 0;
}

void eap4_pack(const struct eap4_input *tx, bool snapshot, struct eap4_message *msg) {
    *msg = (struct eap4_message){
        .type = snapshot ? EAP4_SNAPSHOT : EAP4_INPUT, .len = snapshot ? 10 : EAP4_BODY,
        .body = {tx->seq, tx->seq >> 8, tx->time_ms, tx->time_ms >> 8},
    };
    for (unsigned i = 0; i < 6; i++) {
        msg->body[4 + i] = tx->held >> (8 * i);
    }
    if (!snapshot) {
        memcpy(msg->body + 10, tx->edges, EAP4_HISTORY);
    }
}

int eap4_recover(struct eap4_input *rx, const struct eap4_message *msg,
                 struct eap4_recovery *result) {
    if (msg->subtype || !((msg->type == EAP4_INPUT && msg->len == EAP4_BODY) ||
                          (msg->type == EAP4_SNAPSHOT && msg->len == 10))) {
        return -EINVAL;
    }
    const uint8_t *b = msg->body;
    uint16_t seq = b[0] | (b[1] << 8);
    uint16_t delta = seq - rx->seq;
    if (!delta || delta >= 0x8000) {
        return -EALREADY;
    }
    uint64_t held = 0;
    for (unsigned i = 0; i < 6; i++) {
        held |= (uint64_t)b[4 + i] << (8 * i);
    }
    unsigned count = 0;
    if (msg->type == EAP4_INPUT) {
        for (unsigned i = 0; i < EAP4_HISTORY; i++) {
            uint8_t edge = b[10 + i];
            if (edge) {
                if (count != i || position(edge) >= EAP4_POSITIONS) {
                    return -EBADMSG;
                }
                count++;
            }
        }
    }
    struct eap4_recovery plan = {0};
    if (delta > count) {
        plan.gap = true;
        plan.changed = rx->held ^ held;
    } else {
        uint64_t replay = rx->held;
        plan.count = delta;
        memcpy(plan.edges, b + 10 + count - delta, delta);
        for (unsigned i = 0; i < delta; i++) {
            uint8_t edge = plan.edges[i];
            uint64_t bit = UINT64_C(1) << position(edge);
            if (!!(replay & bit) == !!(edge & 0x80)) {
                return -EBADMSG;
            }
            replay ^= bit;
        }
        if (replay != held) {
            return -EBADMSG;
        }
    }
    rx->held = held;
    rx->seq = seq;
    rx->time_ms = b[2] | (b[3] << 8);
    *result = plan;
    return 0;
}
