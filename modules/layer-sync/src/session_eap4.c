/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include "layer_session.h"

_Static_assert(LS_AIR == EAP4_MAX && LS_BYTES + 2 == EAP4_BODY, "layer profile mismatch");

void ls_stop(struct ls_channel *c) {
    ls_close(&c->state);
    eap4_end(&c->air);
    c->phase = LS_STOPPED;
    c->session_id = 0;
    c->last_state = 0;
}

int ls_start(struct ls_channel *c, enum ls_product product, struct ls_route route,
             enum ls_node self, const uint8_t key[16], uint32_t now, uint32_t timeout) {
    ls_stop(c);
    bool direct = route.link == LS_DIRECT && route.coordinator == LS_LEFT &&
                  route.follower == LS_RIGHT;
    bool mixed = route.link == LS_MIXED && route.coordinator == LS_DONGLE &&
                 (route.follower == LS_LEFT || route.follower == LS_RIGHT);
    if (!timeout || (!direct && !mixed) || (self != route.coordinator && self != route.follower) ||
        (product != LS_EA3 && product != LS_EAAIR)) {
        return -EINVAL;
    }
    c->prx = self == route.coordinator;
    c->started = c->now = now;
    c->timeout = timeout;
    int rc = eap4_begin(&c->air, product == LS_EA3 ? EAP4_EA3 : EAP4_EAAIR,
                         (enum eap4_node)self,
                         (enum eap4_node)(c->prx ? route.follower : route.coordinator),
                         EAP4_LAYERS, EAP4_LAYERS, key, ls_random);
    if (!rc) {
        c->phase = LS_DISCOVERY;
    }
    return rc;
}

bool ls_tick(struct ls_channel *c, uint32_t now) {
    c->now = now;
    if (c->phase == LS_STOPPED) {
        return false;
    }
    if (c->phase == LS_ACTIVE ? (c->state.session && !ls_expire(&c->state, now, c->timeout))
                              : (now - c->started < c->timeout)) {
        return false;
    }
    ls_stop(c);
    return true;
}

int ls_send(struct ls_channel *c, uint8_t frame[LS_AIR]) {
    if (c->phase == LS_STOPPED || c->air.phase == EAP4_WAIT_HELLO) {
        return -EAGAIN;
    }
    if (c->phase != LS_ACTIVE) {
        memcpy(frame, c->air.outgoing, LS_AIR);
        return 0;
    }
    struct eap4_message m = {.type = EAP4_LAYER, .subtype = EAP4_STATE,
                             .flags = EAP4_ACK_REQUEST, .len = EAP4_BODY};
    if (!ls_encode(&c->state, m.body)) {
        return -EOVERFLOW;
    }
    /* First publication time, not the hardware scan time. Stable on retry. */
    if (c->last_state != c->state.sent_id) {
        c->last_state = c->state.sent_id;
        c->changed_ms = c->now;
    }
    m.body[16] = c->changed_ms;
    m.body[17] = c->changed_ms >> 8;
    int rc = eap4_seal(&c->air.link, &m, frame);
    return rc == LS_AIR ? 0 : (rc < 0 ? rc : -EMSGSIZE);
}

static void activate(struct ls_channel *c) {
    memcpy(&c->session_id, c->air.link.prefix, sizeof(c->session_id));
    if (!c->session_id) {
        c->session_id = 1; /* Zero is reserved by the local state engine. */
    }
    ls_open(&c->state, c->session_id, c->prx, c->now);
    c->phase = LS_ACTIVE;
}

int ls_accept(struct ls_channel *c, const uint8_t *frame, size_t len, uint32_t received_at) {
    if (len != LS_AIR) {
        return -EMSGSIZE;
    }
    if (ls_tick(c, received_at) || c->phase == LS_STOPPED) {
        return -ENOTCONN;
    }
    if (frame[0] == 0x40) {
        int rc = eap4_control(&c->air, frame, len);
        if (!rc && c->air.phase == EAP4_ESTABLISHED) {
            activate(c);
        }
        return rc;
    }
    if (frame[0] != (0x40 | (EAP4_LAYER << 2) | EAP4_ACK_REQUEST) ||
        (frame[1] & 15) != EAP4_STATE) {
        return -EBADMSG;
    }
    struct eap4_message m;
    int rc = eap4_data(&c->air, frame, len, &m);
    if (rc) {
        return rc == -ENOTCONN ? -EBADMSG : rc;
    }
    if (c->phase != LS_ACTIVE) {
        activate(c);
    }
    return ls_receive(&c->state, c->session_id, c->air.link.received, m.body, received_at)
               ? 0 : -EBADMSG;
}
