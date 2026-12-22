/* SPDX-License-Identifier: MIT */
#include <errno.h>
#include <string.h>
#include <esb.h>
#include "layer_probe.h"

_Static_assert(CONFIG_ESB_MAX_PAYLOAD_LENGTH >= LS_AIR, "layer frame too large");
_Static_assert(CONFIG_ESB_PIPE_COUNT > LS_NATIVE_RIGHT, "missing layer pipes");

int ls_native_queue(uint8_t pipe, const uint8_t frame[LS_AIR]) {
    if (pipe != LS_NATIVE_LEFT && pipe != LS_NATIVE_RIGHT) {
        return -EINVAL;
    }
    struct esb_payload payload = {.pipe = pipe, .length = LS_AIR};
    memcpy(payload.data, frame, LS_AIR);
    /* PRX preloads an ACK. PTX owner calls esb_start_tx after successful enqueue. */
    return esb_write_payload(&payload);
}

int ls_native_read(struct ls_packet *packet) {
    struct esb_payload payload;
    int rc = esb_read_rx_payload(&payload);
    if (rc) {
        return rc;
    }
    if (!payload.length || payload.length > LS_AIR) {
        return -EMSGSIZE;
    }
    packet->pipe = payload.pipe;
    packet->len = payload.length;
    memcpy(packet->data, payload.data, payload.length);
    return 0;
}
