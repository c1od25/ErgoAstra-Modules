/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define LS_BYTES 16
#define LS_DEPTH 8
#define LS_POSITIONS 128

enum ls_node { LS_LEFT, LS_RIGHT, LS_DONGLE };
enum ls_mode { LS_UNKNOWN, LS_USB_READY, LS_RADIO_ONLINE };
enum ls_link { LS_OFF, LS_DIRECT, LS_MIXED };

struct ls_route {
    enum ls_link link;
    enum ls_node coordinator;
    enum ls_node follower;
};

struct ls_snapshot {
    uint32_t id, held, toggled;
};

/* One serialized owner per HID endpoint. Position slots store layer + 1. */
struct ls_state {
    uint8_t positions[LS_POSITIONS];
    uint32_t held, toggled, remote_held;
    uint32_t local_delta, remote_delta;
    uint64_t session, rx_counter;
    uint32_t ack_time, last_id, peer_id, sent_id, overflow;
    bool coordinator, heartbeat;
    uint8_t head, count;
    struct ls_snapshot queue[LS_DEPTH];
};

struct ls_route ls_route_for(enum ls_mode left, enum ls_mode right);
void ls_open(struct ls_state *s, uint64_t session, bool coordinator, uint32_t now);
void ls_close(struct ls_state *s);
bool ls_expire(struct ls_state *s, uint32_t now, uint32_t timeout);
bool ls_hold(struct ls_state *s, unsigned position, unsigned layer, bool pressed);
bool ls_toggle(struct ls_state *s, unsigned layer);
uint32_t ls_layers(const struct ls_state *s);
bool ls_encode(struct ls_state *s, uint8_t out[LS_BYTES]);
/* Only pass verified, direction-bound frames from the selected peer. */
bool ls_receive(struct ls_state *s, uint64_t session, uint64_t counter,
                const uint8_t in[LS_BYTES], uint32_t received_at);
