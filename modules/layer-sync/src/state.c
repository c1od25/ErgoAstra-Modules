/* SPDX-License-Identifier: MIT */
#include "layer_sync.h"

struct ls_route ls_route_for(enum ls_mode left, enum ls_mode right) {
    if (left == LS_USB_READY && right == LS_USB_READY) {
        return (struct ls_route){LS_DIRECT, LS_LEFT, LS_RIGHT};
    }
    if (left == LS_USB_READY && right == LS_RADIO_ONLINE) {
        return (struct ls_route){LS_MIXED, LS_DONGLE, LS_LEFT};
    }
    if (right == LS_USB_READY && left == LS_RADIO_ONLINE) {
        return (struct ls_route){LS_MIXED, LS_DONGLE, LS_RIGHT};
    }
    return (struct ls_route){.link = LS_OFF};
}

static void publish(struct ls_state *s) {
    if (!s->session) {
        return;
    }
    if (s->last_id == UINT32_MAX) {
        ls_close(s);
        return;
    }
    if (s->heartbeat) {
        /* A change supersedes an idle poll, never a pending input edge. */
        s->count = 0;
        s->heartbeat = false;
    }
    if (s->count == LS_DEPTH) {
        /* Never let an old press block recovery of the current release. */
        s->overflow++;
        s->head = s->count = 0;
    }
    unsigned tail = (s->head + s->count++) % LS_DEPTH;
    s->queue[tail] = (struct ls_snapshot){
        ++s->last_id, s->held, s->coordinator ? s->toggled : s->local_delta};
}

void ls_close(struct ls_state *s) {
    s->session = s->rx_counter = 0;
    s->remote_held = s->remote_delta = s->local_delta = 0;
    s->last_id = s->peer_id = s->sent_id = 0;
    s->head = s->count = 0;
    s->heartbeat = false;
}

void ls_open(struct ls_state *s, uint64_t session, bool coordinator, uint32_t now) {
    ls_close(s);
    s->session = session;
    s->coordinator = coordinator;
    s->ack_time = now;
    publish(s);
    s->heartbeat = true;
}

bool ls_expire(struct ls_state *s, uint32_t now, uint32_t timeout) {
    if (!s->session || now - s->ack_time < timeout) {
        return false;
    }
    ls_close(s);
    return true;
}

bool ls_hold(struct ls_state *s, unsigned position, unsigned layer, bool pressed) {
    if (position >= LS_POSITIONS || (pressed && layer >= 32)) {
        return false;
    }
    uint8_t *slot = &s->positions[position];
    if (!!*slot == pressed) {
        return false;
    }
    *slot = pressed ? layer + 1 : 0;
    uint32_t held = 0;
    for (unsigned i = 0; i < LS_POSITIONS; i++) {
        if (s->positions[i]) {
            held |= UINT32_C(1) << (s->positions[i] - 1);
        }
    }
    if (s->held != held) {
        s->held = held;
        publish(s);
    }
    return true;
}

bool ls_toggle(struct ls_state *s, unsigned layer) {
    if (layer >= 32) {
        return false;
    }
    if (s->session && !s->coordinator) {
        s->local_delta ^= UINT32_C(1) << layer;
    } else {
        s->toggled ^= UINT32_C(1) << layer;
    }
    publish(s);
    return true;
}

uint32_t ls_layers(const struct ls_state *s) {
    return s->held | s->remote_held | s->toggled;
}

static void put32(uint8_t *out, uint32_t value) {
    for (unsigned i = 0; i < 4; i++) {
        out[i] = value >> (8 * i);
    }
}

static uint32_t get32(const uint8_t *in) {
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; i++) {
        value |= (uint32_t)in[i] << (8 * i);
    }
    return value;
}

bool ls_encode(struct ls_state *s, uint8_t out[LS_BYTES]) {
    if (!s->session) {
        return false;
    }
    /* Challenge even on idle links: only an advancing echo renews the lease. */
    if (!s->count) {
        publish(s);
        if (!s->session) {
            return false;
        }
        s->heartbeat = true;
    }
    const struct ls_snapshot *p = &s->queue[s->head];
    put32(out, p->id);
    put32(out + 4, s->peer_id);
    put32(out + 8, p->held);
    put32(out + 12, p->toggled);
    s->sent_id = p->id;
    return true;
}

bool ls_receive(struct ls_state *s, uint64_t session, uint64_t counter,
                const uint8_t in[LS_BYTES], uint32_t received_at) {
    uint32_t id = get32(in), ack = get32(in + 4);
    if (!session || session != s->session || counter <= s->rx_counter ||
        !id || id < s->peer_id || ack > s->sent_id) {
        return false;
    }
    s->rx_counter = counter;
    if (s->count && ack == s->queue[s->head].id) {
        s->ack_time = received_at;
        if (--s->count) {
            s->head = (s->head + 1) % LS_DEPTH;
        }
    }
    if (id == s->peer_id) {
        return true;
    }
    s->peer_id = id;
    s->remote_held = get32(in + 8);
    uint32_t value = get32(in + 12);
    if (!s->coordinator) {
        s->toggled = value;
    } else if (value != s->remote_delta) {
        /* Cumulative XOR is idempotent across retries and full-state recovery. */
        s->toggled ^= value ^ s->remote_delta;
        s->remote_delta = value;
        publish(s);
    }
    return true;
}
